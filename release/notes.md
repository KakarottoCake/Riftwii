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
**RiftWii {{VERSION}}.** Play Wii games straight from a PC's network share, Riivolution mod packs can bring the game's DLC (Rock Band 3 songs), Mario Kart Wii can go online on RiftWii's own server, and a GameCube controller in the Wii's own ports can open the HOME Menu. Every RiftWii offers this update by itself (Settings > Online > Check for updates).

![Home with two games from a network share, marked NET]({{SCREENSHOTS}}2612-251-network.png)

![What's new in this release]({{SCREENSHOTS}}2612-251-whatsnew.png)

## What changed

### Games from your home network
- **Play Wii games from a PC's shared folder.** Put the share's address in `sd:/riftwii/shares.txt` (one per line, for example `smb://name:password@192.168.1.20/Games`), and Home lists the Wii ISO, WBFS and RVZ games it finds there next to your SD and USB games, marked NET. Windows and Samba shares (SMB) and NFS servers both work. Pick one and Play starts it over the network, like any other game.
- **Your last game starts from the share too**, with Auto-start last game on: Home waits for the share's games before it counts down.
- **Keep `shares.txt` private:** it holds the share's password as plain text. RiftWii never writes the password in its logs.
- For now a network game starts without mod packs, and GameCube games on a share are listed but can't start yet. docs/NETSHARES.md has the details.

### Mod packs
- **Riivolution packs can bring the game's DLC.** A pack that uses `<dlc>` (Rock Band packs, for example) now starts, and the game reads its downloadable songs from the pack's folder on the SD card instead of from the Wii's memory. In Dolphin, Rock Band 3 listed a DLC song from a pack this way, with its cover.
- **A USB microphone is no longer mistaken for a controller.** A Logitech USB microphone (Rock Band 3's) used to switch the GameCube adapter on and keep the game from finding the microphone.

### Online
- **A new online server choice: RiftWii.** Pick RiftWii in Online server (on a game's page or in Settings) and retail Mario Kart Wii goes online on RiftWii's own server, keeping its secure connection. A Mario Kart Wii license that was online on another server signs up again the first time, and gets a new friend code there, which friends have to add.
- **The menu finds the network again by itself.** If the Wi-Fi isn't there when RiftWii starts, or the connection drops, Home keeps trying in the background instead of giving up, and the menu no longer freezes while it does.

### Controllers
- **A GameCube controller in the Wii's own ports can open the HOME Menu.** In a Wii game that reads those ports itself (Mario Kart Wii, for example), hold **L, R, Z and Start** for two seconds; **Start** is the HOME button there. Plug the controller in before you start the game. Before, this only worked with a USB GameCube adapter.

### CTGP Revolution
- **CTGP-R starts more reliably from its channel:** a game image with a leftover entry in its partition table is no longer refused, a USB drive without a FAT32 partition is explained on screen, and CTGP-R started natively has room for its own add-on again.

### Menu
- **Made-up covers** are no longer made again and again between the grid and the shelf, and at 4:3 a game's name no longer runs under its source badge.

Thanks to JackW for RiftWii's online server and Mario Kart Wii's sign-in on it.

## What to test

1. **A network share**, if you have a PC with a shared folder: add it to `sd:/riftwii/shares.txt`, check its games show up marked NET, and play one for a while.
2. **Mario Kart Wii on the RiftWii server:** Online server > RiftWii, then go online, race, and check your friend list.
3. **A GameCube controller in the Wii's own ports** in Mario Kart Wii: hold L, R, Z and Start for two seconds and check the HOME Menu opens.
4. **A Rock Band pack with DLC songs**, if you have one: check the songs show up and play.
5. **Start RiftWii with the Wi-Fi off, then turn it on**, and check the covers start downloading by themselves.
6. **CTGP-R from its channel.**
7. **Anything that doesn't work: send a problem report** (Settings > Help > Send a problem report).

## Known issues

- **The new features have only been tried in Dolphin**, not on a real Wii yet: network shares, DLC, the RiftWii server and the GameCube ports' HOME combo.
- **Network games:** no mod packs yet, and GameCube games on a share can't start yet.
- **DLC is read from the SD card only.** A pack on a USB drive or from a network server can't bring DLC yet.
- **The GameCube ports' HOME combo** isn't offered when the GameCube adapter setting is On but no adapter is plugged in. Set it to Automatic.
- **The CTGP-R update install** has only been tried in Dolphin: a real Wii, a power cut during the install and a full SD card haven't been tried yet.
- **No crash log for a game while a Controllers act as choice is picked.** Set it back to Default to get one.
- **Super Monkey Ball: Banana Blitz and WarioWare: Smooth Moves** don't work with Controllers act as yet.
- **The GameCube crash screen doesn't go back to RiftWii** on A or HOME for some players; the console has to be turned off. A photo of the screen helps.
- **Super Smash Bros. Brawl's Reset** still loses the GameCube adapter on an SD card over 2 GB.
- **Phantasy Star Online Episode I & II Plus** doesn't start yet without patches.
- **The Wii U GamePad** works in the menu only when RiftWii runs as a Wii VC inject, and never in games.
- **Japanese and Korean players** can search Settings only by the English words each setting carries: the search keyboard has a to z.
