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
**RiftWii {{VERSION}}.** Settings is laid out in sections, CTGP Revolution's updates install from RiftWii, game pages show play time, and game lists and RVZ games load faster. Every RiftWii offers this update by itself (Settings > Online > Check for updates).

![Settings: sections on the left, their options on the right]({{SCREENSHOTS}}2612-173-settings.png)

![The Picture section]({{SCREENSHOTS}}2612-173-settings-section.png)

## What changed

### Settings
- **Sections on the left, options on the right.** Pick Picture, Games, Controllers, Home, Menu, Online, Drives or Help, and only that section's options show. Search (the 1 button) still finds any setting.
- **Plainer words everywhere.** About 210 hints, buttons and labels in Settings and on game pages were rewritten in short, everyday words, in all six translations.
- **Rows are simpler.** Switches no longer have On or Off written beside them, and leaving Settings asks once whether to restart when a change needs it.
- **Pick your own folder for Riivolution mod packs:** Settings > Drives > Pack folder.
- **Download all 3D covers at once:** Settings > Online > Download all 3D covers.

### Games
- **CTGP Revolution updates install from RiftWii.** When CTGP-R has an update, RiftWii asks, downloads it and installs it before the game starts, checking every file against CTGP-R's own signature and file list. If the power goes out during the install, it is undone at the next start. Before, the update never finished installing under RiftWii.
- **Play time.** A Wii game's page shows how long you've played it, read from the Wii's own play record.
- **Faster game lists.** RiftWii remembers what it found on your drives, so Home lists a large USB drive much faster after the first time.
- **Faster RVZ games.** RVZ games read their data in bigger pieces, so they load faster. The RVZ note before a game starts has Don't show again.
- **Open an SD card game while USB drives are still being read**, and WiiWare on the SD card is remembered between starts.
- **Packs ask before they lose their SD card files.** A pack with its own code (Pulsar packs, for example) now says before the game starts when it won't be able to read or save its settings, ghosts or leaderboards on the SD card. Packs that only change the game's memory (60 fps, widescreen) no longer get that question at all.

### GameCube
- **Sonic Adventure 2 Battle (USA)** gets past its title screen and plays its levels.
- **Memory cards split into many pieces** on the SD card or USB drive work now, as Bring your Nintendont saves can leave them.
- **A memory card that couldn't be connected** is named on Home, Play asks first, and the game's Saves pages say so.
- **240p on a Wii set to PAL**: US and Japanese GameCube games in 240p now follow the Wii's TV setting (PAL 60) instead of always sending NTSC, which RGB SCART cables showed red or without colour.

### Menu
- **The opening sound plays when RiftWii opens**, Play only clicks, and the loading screen follows your theme.
- **Start answers question boxes** like A does.
- **Widescreen screenshots** are saved in the shape shown on the TV.
- **3D covers no longer stay flat** after a failed load or a slow download.
- **Smoother page turns on Home** and a smoother RiftWii channel start screen.
- **Problem reports go to dpaste.com first**, since paste.rs refuses every upload.
- **Emulator covers and banners** still download when libretro's thumbnail server is down.

Thanks to quatric for the faster game lists and RVZ games.

## What to test

1. **Settings: go through each section.** Check every option is where you'd expect it, and that the words are clear in your language.
2. **CTGP Revolution with an update waiting.** Let RiftWii install it, then check CTGP-R starts and shows the new version.
3. **Play a Wii game for a while, then look at its page.** Check the play time is shown and about right.
4. **A big USB drive: start RiftWii twice.** The second time, Home should list the games much faster.
5. **An RVZ game.** Check it loads at least as fast as before and plays normally.
6. **A GameCube game in 240p on a Wii set to PAL**, if you use RGB SCART.
7. **Anything that doesn't work: send a problem report** (Settings > Help > Send a problem report).

## Known issues

- **The CTGP-R update install** has only been tried in Dolphin: a real Wii, a power cut during the install and a full SD card haven't been tried yet.
- **240p for GameCube games on a Wii set to PAL** hasn't been tried on a real Wii; Dolphin can't act as one.
- **No crash log for a game while a Controllers act as choice is picked.** Set it back to Default to get one.
- **Super Monkey Ball: Banana Blitz and WarioWare: Smooth Moves** don't work with Controllers act as yet.
- **The Zelda OoT / Master Quest disc**: picking a game went black in one Dolphin setup. A problem report from a real Wii helps.
- **The GameCube crash screen doesn't go back to RiftWii** on A or HOME for some players; the console has to be turned off. A photo of the screen helps.
- **SpongeBob SquarePants: The Movie (PAL)** crashes at random for one tester, and **Cars 2** doesn't start for another. A problem report helps.
- **CTGP-R online:** a whole race and a Time Trial upload haven't been tried from RiftWii yet.
- **Super Smash Bros. Brawl's Reset** still loses the GameCube adapter on an SD card over 2 GB.
- **Phantasy Star Online Episode I & II Plus** doesn't start yet without patches.
- **The Wii U GamePad** works in the menu only when RiftWii runs as a Wii VC inject, and never in games.
- **Japanese and Korean players** can search Settings only by the English words each setting carries: the search keyboard has a to z.
