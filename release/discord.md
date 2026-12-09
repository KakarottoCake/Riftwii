<!--

The message to the testers' Discord channel for the next release, posted

by the release workflow after the GitHub release is up. Discord's own

markdown: at most 2000 characters once filled in (the workflow counts).

-->
{{TESTER_ROLE}} RiftWii {{VERSION}} is out. {{RELEASE_URL}}

* **Choose which Wii Remote is Player 1 to 4**: press HOME in RiftWii, pick the battery bar, choose Assign on a card and press a button on that Wii Remote. The game gets the same numbers.
* **Cheats**: pick which cheat file a game uses (your own in `sd:/txtcodes` or `sd:/codes` works too), and edit a cheat's code on the Wii with Edit code.
* **Restarts**: a GameCube game switching programs or a Wii game's own Reset shows a launch screen instead of black text.
* **GameCube games** no longer ask about progressive scan.
* Also: a GameCube controller playing as a Wii controller no longer counts as two players, every player's hand in the HOME Menu moves with the control stick, and CTGP-R no longer freezes on a Wii U with the GameCube adapter (thanks grantendo for the controller work).

Please test: player numbers in a game with several players (only tried in Dolphin so far), a cheat file of your own with Edit code, a GameCube game with 480p on and off, and CTGP-R on a Wii U with the adapter plugged in.

Logs: Settings > Help > Send a problem report, then post the QR code's link here.

![Player numbers](docs/screenshots/2612-457-players.png)
![Cheat file](docs/screenshots/2612-457-cheatfile.png)
