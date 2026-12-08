<!--

The message to the testers' Discord channel for the next release, posted

by the release workflow after the GitHub release is up. Discord's own

markdown: at most 2000 characters once filled in (the workflow counts).

-->
{{TESTER_ROLE}} RiftWii {{VERSION}} is out. {{RELEASE_URL}}

**Play Wii games from your PC over the network**
1. On the PC, share the folder with your Wii games (ISO, WBFS or RVZ). Windows: right-click the folder > Properties > Sharing > Share.
2. Find the PC's IP address: on Windows, type `ipconfig` in a Command Prompt and use the IPv4 address (like `192.168.1.20`).
3. In RiftWii: Settings > Drives > Network shares > Add share. Server: that IP. Share and folder: the shared folder's name. User name and password: your Windows login (for a Microsoft account, its email and password, not your PIN).
4. Press Test connection, then Save. Back on Home, the PC's games show up marked NET. Pick one and Play.

If Test connection can't reach the PC, set the PC's network to Private in Windows settings.

Windows 11 Pro asks for a security feature RiftWii doesn't have yet. Until it does, run this once in PowerShell as administrator: `Set-SmbServerConfiguration -RequireSecuritySignature $false`. Windows 10 and 11 Home don't need it. A wired Wii (USB LAN adapter) streams best. Mod packs don't work on network games yet.

**Also new**
* Network games stream much faster.
* Classic Controllers can play as GameCube controllers or Wii Remotes (game page > Options > Controllers act as), and a GameCube controller playing as a Wii Remote now rumbles (thanks grantendo).
* Crash logs can be turned off per game (game page > Options > Crash logs), for a game with its own crash screen, like Galaxy 2 with a debug pack.
* Rock Band DLC folders take a WAD unpacker's files as they are.

Please test: a network game from your PC (a Windows PC especially: so far it's only been tried with a Linux share), a Classic Controller as a GameCube controller, and rumble.

Logs: Settings > Help > Send a problem report, then post the QR code's link here.

![Add a network share](docs/screenshots/2612-425-addshare.png)
![Crash logs switch](docs/screenshots/2612-425-crashlogs.png)
