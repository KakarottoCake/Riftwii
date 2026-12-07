<!--

The message to the testers' Discord channel for the next release, posted

by the release workflow after the GitHub release is up. Discord's own

markdown: at most 2000 characters once filled in (the workflow counts).

-->
{{TESTER_ROLE}} RiftWii {{VERSION}} is out. {{RELEASE_URL}}

* **Games from a network share**: list `smb://` or `nfs://` shares in `sd:/riftwii/shares.txt` and their Wii ISO, WBFS and RVZ games show on Home, marked NET, and play over the network.
* **DLC in mod packs**: Riivolution packs with `<dlc>` (Rock Band songs) start, reading the songs from the SD card.
* **RiftWii online server**: Online server > RiftWii takes Mario Kart Wii online on our own server (thanks JackW).
* **HOME Menu from the Wii's own GameCube ports**: hold L, R, Z and Start for two seconds.
* Also: the menu finds the network again by itself, CTGP-R starts more reliably from its channel, and a Logitech USB mic is no longer taken for a controller.

Please test: a network share if you have one, Mario Kart Wii on the RiftWii server, the GameCube ports' HOME combo, a Rock Band pack with DLC, and CTGP-R from its channel. None of this has been tried on a real Wii yet.

Sending logs (you don't need to take out your SD card): in RiftWii go to Settings > Help > Send a problem report, scan the QR code or copy the link, and post it here.

![Network games on Home](docs/screenshots/2612-251-network.png)
![What's new](docs/screenshots/2612-251-whatsnew.png)
