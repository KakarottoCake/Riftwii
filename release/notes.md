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
**RiftWii {{VERSION}}.** Network games are now set up in Settings instead of a text file, and they load much faster. Classic Controllers can play as GameCube controllers, a GameCube controller standing in for a Wii Remote now rumbles, and crash logs can be turned off for a game with its own crash screen. Every RiftWii offers this update by itself (Settings > Online > Check for updates).

![Settings > Drives > Network shares > Add share]({{SCREENSHOTS}}2612-425-addshare.png)

![A game's settings with the new Crash logs switch]({{SCREENSHOTS}}2612-425-crashlogs.png)

![What's new in this release]({{SCREENSHOTS}}2612-425-whatsnew.png)

## What changed

### Games from your home network
- **Set up network shares in Settings.** Go to **Settings > Drives > Network shares > Add share**. Pick SMB (a Windows PC, Samba or a NAS) or NFS, type the PC's IP address, the shared folder's name, and your user name and password, then press **Test connection** and **Save**. The PC's Wii games show up on Home marked NET. You no longer have to edit `sd:/riftwii/shares.txt` by hand (it still works, and the page keeps what you wrote there).
- **How to play from a Windows PC:**
  1. On the PC, share the folder with your Wii games (ISO, WBFS or RVZ): right-click the folder > Properties > Sharing > Share.
  2. Find the PC's IP address: type `ipconfig` in a Command Prompt and use the IPv4 address (like `192.168.1.20`).
  3. In RiftWii, add the share as above. User name and password are your Windows login; for a Microsoft account that's its email and password, not your PIN.
  4. If Test connection can't reach the PC, set the PC's network to Private in Windows' network settings.
- **Windows 11 Pro needs one extra step for now.** It asks for a security feature RiftWii doesn't have yet (signed connections). Until it does, run this once in PowerShell as administrator: `Set-SmbServerConfiguration -RequireSecuritySignature $false`. Windows 10, Windows 11 Home and Samba don't need it.
- **Network games load much faster.** RiftWii keeps the parts of the game it read last and reads ahead while you play, so loading screens are much shorter.
- **Problem reports leave out your share settings**, so the password in them never goes into a report.

### Controllers
- **Classic Controllers can play as GameCube controllers.** On a Wii game's page, Options > Controllers act as > GameCube controller makes each Classic Controller play as a GameCube controller in games that read the GameCube ports. Classic Controllers also play the Wii Remote choices (Wii Remote + Nunchuk, Sideways, Pointing), and their HOME button opens the HOME Menu.
- **A GameCube controller playing as a Wii Remote rumbles** when the game rumbles that Wii Remote.
- **More room in the game's main memory.** RiftWii's in-game controller code moved out of the game's main memory, freeing 14 to 46 KB there. That helps games that are tight on memory, like New Super Mario Bros. Wii opening the HOME Menu.
- **Crash logs work again while a Controllers act as choice is picked.**
- Thanks to grantendo for this work.

### Crash logs
- **Crash logs can be turned off for one game.** A Wii game's Options page has a new **Crash logs** switch (On by default). Turn it off for a game that has its own crash screen, like Super Mario Galaxy 2 with a pack that turns its crash screen on: with RiftWii's crash recorder on, that screen couldn't be scrolled.

### Mod packs and code builds
- **Rock Band DLC folders take a WAD unpacker's files as they are** (the `.app` files and the `.tmd` file), so you don't have to rename them.
- **Project+ starts again:** the codes RiftWii runs once before the game no longer write over RiftWii's own loader.

### Starting games
- **Fewer refused launches after the cIOS reload.** A launch sometimes stopped with "memory damaged during the reload" when nothing was wrong; that check no longer misfires.

## What to test

1. **A network game from a Windows PC.** So far network games have only been tried with a Linux (Samba) share, so a Windows PC matters most. Set it up in Settings > Drives > Network shares, press Test connection, then play for a while.
2. **A Classic Controller as a GameCube controller:** a Wii game's Options > Controllers act as > GameCube controller.
3. **Rumble:** a GameCube controller playing as a Wii Remote in a game that rumbles.
4. **Crash logs off** in a game with its own crash screen, if you have one.
5. **Project+** and other code builds.
6. **Anything that doesn't work: send a problem report** (Settings > Help > Send a problem report).

## Known issues

- **Windows 11 Pro shares need the PowerShell step above** until RiftWii supports signed connections.
- **Network games have only been tried with a Linux share and in Dolphin**, not with a Windows PC or on a real Wii yet.
- **Network games:** no mod packs yet, and GameCube games on a share can't start yet.
- **DLC is read from the SD card only.** A pack on a USB drive or from a network server can't bring DLC yet.
- **New Super Mario Bros. Wii (newer discs)** can hang at the first screen with Sideways Wii Remote picked and a Classic Controller connected at start.
- **Super Monkey Ball: Banana Blitz and WarioWare: Smooth Moves** don't work with Controllers act as yet.
- **The GameCube crash screen doesn't go back to RiftWii** on A or HOME for some players; the console has to be turned off. A photo of the screen helps.
- **Super Smash Bros. Brawl's Reset** still loses the GameCube adapter on an SD card over 2 GB.
- **Phantasy Star Online Episode I & II Plus** doesn't start yet without patches.
- **The Wii U GamePad** works in the menu only when RiftWii runs as a Wii VC inject, and never in games.
- **Japanese and Korean players** can search Settings only by the English words each setting carries: the search keyboard has a to z.
