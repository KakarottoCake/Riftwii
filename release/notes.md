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
**RiftWii {{VERSION}}.** GameCube controllers can now play Wii games that want a Wii controller. Every RiftWii offers this update by itself (Settings > Check for a new version).

![A game's Options: the new Controllers act as row]({{SCREENSHOTS}}2611-361-controllers-act-as.png)

![The choices: Classic Controller, Wii Remote + Nunchuk, Sideways Wii Remote, Pointing Wii Remote]({{SCREENSHOTS}}2611-361-controllers-choices.png)

## What changed

### GameCube controllers in Wii games
- **Turn it on with Controllers act as on a game's page > Options, under Other.** The choice is kept for each game.
- **Four choices: Classic Controller, Wii Remote + Nunchuk, Sideways Wii Remote, Pointing Wii Remote.** Pick the one the game itself is played with, as listed on the box or on the game's About tile.
- **Default changes nothing.** If a pack you turned on asks for one of the choices, Default follows it and the row says so, for example Default (Classic). A choice you make always wins over what a pack asks for.
- **Works on the GameCube controller adapter and on a Wii's own GameCube ports.** Port 1 plays as Wii Remote 1, port 2 as Wii Remote 2, and so on.
- **Hold L + R + Z + Start for two seconds to open the game's HOME Menu.** Where the game has none, the same hold goes back to RiftWii instead.
- **A real Wii Remote that's turned on takes over its player.** The GameCube controller gets the player back when the Wii Remote is turned off.
- **Swings, punches, throws and other motion-heavy moves need a controls pack.** The shake button gives a short, steady shake, which covers most shake-to-do moves but not gestures that each game reads in its own way.
- **What each button does, and how each game plays.** The buttons for each choice are in the [controller guide](https://github.com/KakarottoCake/Riftwii/blob/main/docs/CONTROLLER_OVERRIDE.md), and how each game plays is in the [games table](https://github.com/KakarottoCake/Riftwii/blob/main/docs/CONTROLLER_OVERRIDE_GAMES.md). Most games were checked in Dolphin and some on a Wii U in Wii mode with the GameCube adapter. It hasn't been tried on a Wii's own GameCube ports yet.
- **Thanks to grantendo.**

## What to test

1. **Pick a choice for a game from the table and play.** Use the choice the game itself is played with, with a GameCube controller and no Wii Remote.
2. **Hold L + R + Z + Start for two seconds.** Check it opens the game's HOME Menu, or goes back to RiftWii where it has none.
3. **Turn on a real Wii Remote for the same player, then turn it off.** Check it takes over, and the GameCube controller gets the player back.
4. **If you have a Wii with GameCube ports, play on them.** Most checks so far were in Dolphin or on a Wii U with the adapter.
5. **Anything that doesn't work: send a problem report.** Say the game, the choice picked, and what happened.

## Known issues

- **No crash log for a game while a Controllers act as choice is picked.** Set it back to Default to get one, as the guide says.
- **Super Monkey Ball: Banana Blitz and WarioWare: Smooth Moves don't work with it yet.**
- **Ghostbusters: The Video Game and 007: Quantum of Solace don't get it.** RiftWii keeps its controller code out of these games for now.
- **Excite Truck freezes if L + R + Z + Start is held mid-race.** Hold it at the title screen instead, or quit the race from the game's pause menu first.
- **The Zelda OoT / Master Quest disc**: picking a game went black in one Dolphin setup on 2611-270 and the build before it. It worked when the fix was made. A problem report from a real Wii helps.
- **Get more mods, Get a save and Miis** were tried in Dolphin only.
- **The way back from a WAD game or a game with emulated-NAND saves** hasn't been tried on a real Wii or vWii yet.
- **The Rift Store** hasn't been tried on a real Wii yet: its downloads, a full SD card, and Stop while files are being put in place.
- **WiiWare and Virtual Console from another region** don't get the language fallback yet.
- **The GameCube crash screen doesn't go back to RiftWii** on A or HOME for some players; the console has to be turned off. It does in Dolphin. A photo of the screen helps.
- **SpongeBob SquarePants: The Movie (PAL)** crashes at random for one tester, and **Cars 2** doesn't start for another. Both are being looked into; a problem report helps.
- **GameCube games on PAL 60**, and **GameCube 16:9** since its fix, haven't been tried on a real Wii.
- **Copying saves or Miis into the Wii's own memory** (Manage emulated NAND) hasn't been tried on a real Wii yet.
- **CTGP-R online:** a whole race and a Time Trial upload haven't been tried from RiftWii yet.
- **Super Smash Bros. Brawl's Reset** still loses the GameCube adapter on an SD card over 2 GB.
- **Phantasy Star Online Episode I & II Plus** doesn't start yet without patches.
- **Everything or Nothing's THX and MGM logo movies** show in the wrong colors.
- **The DualShock 3 over USB** hasn't been confirmed to work yet.
- **The Wii U GamePad** works in the menu only when RiftWii runs as a Wii VC inject, and never in games.
- **xdelta patches that really compress a part** are still refused.
- **Japanese and Korean players** can search Settings only by the English words each setting carries: the search keyboard has a to z.
