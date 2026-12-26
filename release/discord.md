<!--

The message to the testers' Discord channel for the next release, posted

by the release workflow after the GitHub release is up. Discord's own

markdown: at most 2000 characters once filled in (the workflow counts).

-->
{{TESTER_ROLE}} RiftWii {{VERSION}} is out. Please update before January 6: from then on, older versions can't host a RiftPlay room. Everyone in a room needs this version.

**RiftPlay**
* GameCube, USB and Classic Controllers play as Wii Remotes in Wii games (set Controllers act as on the game's page)
* Wii Party players no longer get different minigames
* One failed SD or USB read no longer ends a shared game. That was one of the ways Sluggers games split
* When a game splits, the reports now show where the connection got lost

**Also new**
* Press A on a game's box to turn it around in 3D and take the disc out (needs Disc art on)
* Move homebrew apps on Home with B+A
* GameCube LAN play lists the public rooms, no code to type
* Settings > Drives > Look for games at start can be turned off
* Big mods like Mario World Series for Sluggers start
* RVZ games on USB try the next d2x cIOS when the first can't read the drive
* RESET or HOME on a keyboard no longer drops you to the Wii Menu
* A big code cleanup with 18 bug fixes. If something worked before and doesn't now, tell us

**To test, please**
1. RiftPlay with a GameCube or USB controller as a Wii Remote
2. Wii Party and Sluggers in RiftPlay
3. Start RiftWii from its channel, then go back to the Wii Menu
4. A disc with a pack and a USB game: save, quit, load
5. The HOME Menu with a GameCube controller, closed with Start, and an in-game screenshot
6. GameCube LAN play from the room list

Sending logs (you don't need to take out your SD card anymore): in RiftWii go to Settings > Help > Send a problem report, scan the QR code or copy the link, and post it here with what you tested. For RiftPlay, send one from every console.

{{RELEASE_URL}}

![A game's box in 3D](docs/screenshots/box-inspect-disc.png)
![What's new](docs/screenshots/2612-1489-whats-new.png)
