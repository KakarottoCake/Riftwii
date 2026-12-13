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
**RiftWii {{VERSION}}.** Home's All games page has a new look with bigger covers, and no name or text is cut off anywhere in the menus any more. Twilight Princess, Resident Evil 4, Ghostbusters and several GameCube games work better, and the menu has more free memory. Every RiftWii offers this update by itself (Settings > Online > Check for updates).

![The new All games page]({{SCREENSHOTS}}2612-605-home.png)

## What changed

### Home and the menus
- **All games has a new look.** The covers are bigger and evenly spaced, each stands on a soft shadow, and the picked game's name sits on a card under the covers with where it is (SD card, USB drive...), its region and when you last played it.
- **No more cut-off text.** A long game name now goes smaller and onto more lines instead of ending in "...": on Names and Channels tiles, on the name card and on made-up covers. Long help notes and messages roll up slowly so you can read all of them, and Settings rows with a long name shrink it to fit beside their button.
- **Game boxes look like real Wii cases**, with a thin plastic edge in the case's own color from GameTDB.
- **The disc drive's box is a picture now**: a disc floating over a light blue stage, like a Wii case's cover.
- **Settings > Credits and license is easier to read**, grouped under headings.
- **"Pages at the sides" is now only offered for the Channels view**, the only one that shows other pages.

### Games
- **The Legend of Zelda: Twilight Princess** no longer freezes at the wrist-strap screen or plays without music, and keeps screenshots, crash logs, cheats and Controllers act as.
- **Resident Evil 4 and 007: Quantum of Solace** keep screenshots, crash logs, cheats, Controllers act as and the GameCube adapter's Reset.
- **Ghostbusters: The Video Game** no longer says the Wii Remote's connection was interrupted when GameCube controllers play as Wii controllers and its Nunchuk stick works.
- **Brawl, Animal Crossing: City Folk, Excite Truck, Endless Ocean and My Pokémon Ranch see SD cards over 2 GB.** Their old SD card code couldn't read bigger cards, so RiftWii used to hide the card from them.
- **GameCube games:** Super Monkey Ball 2 and Puyo Pop Fever no longer freeze on a real Wii, Billy Hatcher and the Giant Egg can save to its memory card, Super Monkey Ball shows RiftWii's crash screen again, and disc music keeps playing instead of stopping.
- **Online server has a NoSSL choice** that only switches a game's https addresses to http, for games already patched for a server.

### GameCube memory cards
- **Real memory cards are easier to use.** RiftWii waits for a card to settle instead of calling it missing, offers slot B when slot A is empty, and says plainly when a card can't be read.
- **The game page's Memory card option opens a list**, and asks about saves staying behind once instead of at every step. A Home tile's memory card choice now reaches the launch whatever it is.

### Controllers
- **A USB pad playing as a Classic Controller or Wii Remote has L, R, ZL, ZR, - and HOME**, placed as on a Wii U Pro Controller.
- **Big code builds such as Project M EX Remix have room again** with the GameCube adapter and a DualSense or Xbox 360 pad, and a code build that writes where the pad code goes now keeps the adapter instead of losing every controller.
- **A USB controller plugged in during a game** is picked up even when it has several parts (sound and gamepad).
- **The pad code is 2 to 6 KB smaller**, so games keep more of their memory.

### Memory and speed
- **The menu has about 440 KB more free memory**, and MP3 menu music now loads only when it plays, which frees about 200 KB more.
- **SD card games list faster**: GameCube images are no longer measured at every start.

## What to test

1. **Start RiftWii on a real Wii or Wii U**, from the Homebrew Channel and from the RiftWii channel, and check the menu comes up. The memory changes have been checked in emulators only.
2. **Home**: look through All games and the other views (Settings > Home tiles) and check that no name is cut off and nothing overlaps.
3. **Twilight Princess, Resident Evil 4, Brawl or City Folk** if you have them, Brawl and City Folk with an SD card over 2 GB.
4. **A real GameCube memory card**, in slot A or B.
5. **Anything that doesn't work: send a problem report** (Settings > Help > Send a problem report).

## Known issues

- **The memory changes (this release's and the last one's), the new All games page, the 3D covers wheel and Start at power-on** have been tried in emulators only, not on a real Wii or Wii U yet.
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
