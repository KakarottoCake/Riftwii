# Controller override

The controller override lets another controller stand in for a Wii controller, so a Wii game that wants a Wii Remote, a Nunchuk or a Classic Controller can be played without one. The game sees the Wii controller it expects; RiftWii fills it in from the controller in your hand.

**Today it works with GameCube controllers**: on the Wii U's GameCube controller adapter (or a copy that works like it) and on a Wii's own GameCube ports. A USB controller RiftWii has a mapping for works too, as the GameCube controller it plays as. It also works the other way round: a real Classic Controller can play as a GameCube controller, for games that take GameCube controllers but not a Classic Controller (the **GameCube controller** choice, below). A real Classic Controller can also play as a Wii Remote, with the same Wii Remote choices (below).

This page says what the override does, what it doesn't, and how to help test it. How each game does is in [CONTROLLER_OVERRIDE_GAMES.md](CONTROLLER_OVERRIDE_GAMES.md).

## Turning it on

Open a game's page, choose **Options**, and find **Controllers act as** under Other:

- **Default**: no override. GameCube controllers work only in games made for them (Mario Kart Wii, Super Smash Bros. Brawl and others), as before. If a mod pack you turned on for the game asks for one of the choices below, Default follows it, and the row says so, for example "Default (Classic)". With no such pack and a USB controller RiftWii can use plugged in when you start the game (one it has a layout for, with USB input on in Settings), each USB controller plays as a Classic Controller, and the row reads "Default (USB: Classic)": the GameCube adapter's controllers and the Wii's own GameCube ports stay GameCube controllers. The USB controllers take the first free Wii Remote numbers, so with one GameCube controller on the adapter and one USB controller, the USB controller is player 1 of the Wii Remotes, which a one-player game reads. In a game that takes only GameCube controllers, pick **GameCube controller** to play the USB controllers as GameCube controllers there. A code mod (a Brawl build such as Project M) keeps USB controllers as GameCube controllers, as does New Super Mario Bros. Wii, which takes no Classic Controller and needs most of the memory. Otherwise the row reads "Default (Off)".
- **Classic Controller**
- **Wii Remote + Nunchuk**
- **Sideways Wii Remote**
- **Pointing Wii Remote**
- **GameCube controller**: the other way round, each Classic Controller plays as a GameCube controller (see [Classic Controllers as GameCube controllers](#classic-controllers-as-gamecube-controllers)).

With the first four, each GameCube controller plays as that Wii controller: port 1 as Wii Remote 1, port 2 as Wii Remote 2, and so on. The game doesn't see it as a GameCube controller as well, so a game that takes both kinds (Mario Kart Wii, Super Smash Bros. Brawl) counts each person once. A choice you make always wins over what a pack asks for. The setting is kept for each game.

Which one to pick: the one the game itself is played with. The back of the box, or the game's **About** tile, lists the controllers it takes. If a game takes a Classic Controller, that's usually the best fit, because nothing has to be faked. One limit: a GameCube controller has no button for the Classic Controller's ZL or −, so for a game that needs either, pick another controller the game takes, or use a pack that gives them a button.

## The buttons (GameCube controller)

**Classic Controller**

| GameCube | Classic Controller |
| --- | --- |
| Control stick, C-stick | Left stick, right stick |
| A, B, X, Y | a, b, x, y |
| L, R | L, R |
| Z | ZR |
| Start | + |
| D-pad | D-pad |

**Wii Remote + Nunchuk**

| GameCube | Wii Remote + Nunchuk |
| --- | --- |
| Control stick | Nunchuk stick |
| A, B | A, B |
| Y | 2 |
| Z | − |
| Start | + |
| L, R | Nunchuk Z and C (a light pull counts) |
| D-pad | D-pad |
| X | Shake the Wii Remote |
| C-stick | Move the pointer (it shows while the game has a pointer up, and for 2 seconds after the C-stick moves; in a game whose pointer switch RiftWii doesn't find, the 2006 games among them, it stays where you left it) |

**Sideways Wii Remote** (held like a NES pad, D-pad on the left)

| GameCube | Sideways Wii Remote |
| --- | --- |
| A | 2 |
| B | 1 |
| X | A |
| Y | B |
| Z | − |
| Start | + |
| D-pad, control stick | D-pad, turned the way it reads held sideways (right is right on screen) |
| R | Shake the Wii Remote |
| C-stick | Tilt it like a steering wheel, or move the pointer while the game uses one |
| L (tap) | Tapped on its own, with nothing else held: show the pointer and keep it up, or hide it again, in games that use one (a C-stick move also shows it for 2 seconds) |

**Pointing Wii Remote** (aimed at the screen)

| GameCube | Pointing Wii Remote |
| --- | --- |
| Control stick | Move the pointer |
| A, B | A, B |
| X | 1 |
| Y | 2 |
| Z | − |
| Start | + |
| D-pad | D-pad |
| C-stick | Twist it (roll) |
| R | Shake it |

In every choice, holding **L + R + Z + Start** together for two seconds opens the game's HOME Menu on that player's own controller. Where RiftWii can't open the game's HOME Menu (a game without one, or one whose HOME Menu RiftWii doesn't find), the same hold goes back to RiftWii instead, as long as RiftWii found the game's way back; if it didn't, the combo does nothing, and `sd:/riftwii/boot.log` says so. With Settings > **Leaving a game** set to **HOME only**, the combo does nothing; a Classic Controller's HOME still opens the game's HOME Menu (below). While the game's HOME Menu is open, every player's hand in it moves with the control stick (a Classic Controller's left stick), whoever opened it.

The combo opens the HOME Menu without the adapter too, in a Wii game that reads the Wii's own GameCube ports itself (Mario Kart Wii, Super Smash Bros. Brawl), when a GameCube controller is plugged into one of those ports as the game starts. Plugging it in later, after the game has started, doesn't add the combo; a Wii U has no GameCube ports.

A real Wii Remote that's turned on for the same player takes over from the GameCube controller, and the GameCube controller gets the player back when the Wii Remote is turned off. Meanwhile, in a game that takes GameCube controllers too, the GameCube controller plays as one.

## Classic Controllers as Wii Remotes

With **Wii Remote + Nunchuk**, **Sideways Wii Remote** or **Pointing Wii Remote** picked, each Classic Controller (or Classic Controller Pro) plays as that Wii controller too, for games that don't take a Classic Controller.

- **The buttons** are where a GameCube controller's are in the tables above: a, b, x, y as A, B, X, Y; L and R as L and R; ZR and ZL as Z; + as Start; the left stick as the control stick and the right stick as the C-stick. On top of that, − is the Wii Remote's − and + its +. HOME opens the game's HOME Menu the way L + R + Z + Start does on a GameCube controller (a Classic Controller has no combo), so the left stick moves the menu's pointer, A picks and HOME closes it. In a game whose HOME Menu RiftWii doesn't find, HOME is the Wii Remote's own HOME instead.
- **Player numbers:** a GameCube controller keeps its port's number (port 1 is Wii Remote 1, and so on), since the port is yours to pick. Each Classic Controller plays as its own Wii Remote's number where that's free, otherwise as the first number no GameCube controller and no other Wii Remote uses. So with a GameCube controller in port 1 and a Classic Controller on the only Wii Remote, the GameCube controller is player 1 and the Classic Controller player 2. With all four numbers in use, one more Classic Controller does nothing until a number is free: whoever is already playing keeps playing.
- **Only the Classic Controller counts:** the Wii Remote it's plugged into is just its link. Its own buttons, pointing and shaking don't reach the game, and the game doesn't see it as a controller of its own.
- **Only in games where RiftWii can read it:** this takes the same reading as with **GameCube controller** (below): the game's WPADSetDataFormat with RiftWii's hook on it, and the game's WPADRead or a KPAD read that knows a Classic Controller. Where that's missing, or a hook doesn't go in, the Classic Controller stays the game's own and the game sees its Wii Remote as usual; the log says "Classic Controllers stay the game's own" with the reason. The game's KPAD read and WPADProbe are needed too, with RiftWii's hooks on them, also where RiftWii reads through WPADRead. And some launches leave the choice out whatever the game has (see **Where it's left out**, below).

## Classic Controllers as GameCube controllers

Pick **GameCube controller** for a game that takes GameCube controllers but not a Classic Controller (Sonic Riders: Zero Gravity, for one). Each Classic Controller (or Classic Controller Pro) on a Wii Remote then plays as a GameCube controller:

| Classic Controller | GameCube |
| --- | --- |
| a, b, x, y | A, B, X, Y |
| L, R | L, R (a Classic Controller Pro's click counts as a full press) |
| ZR, ZL | Z |
| +, − | Start |
| D-pad | D-pad |
| Left stick, right stick | Control stick, C-stick |
| HOME | Opens the game's HOME Menu (and closes it again) |

- **Which port:** each Classic Controller takes the first free GameCube port the first time it's seen in the game, and keeps it until you leave the game. A GameCube controller (on the adapter or a Wii's own ports) keeps its own port, so a GameCube controller and a Classic Controller can play together. If a GameCube controller turns up in a Classic Controller's port later (the adapter can start after the Wii Remotes), the GameCube controller plays there and the Classic Controller moves to the next free port. And if a Classic Controller is unplugged while every other port is in use, another Classic Controller can take its port; plugged back in, it takes the next free one. A Classic Controller with no free port at all (four GameCube controllers already playing) is left to the game as a Classic Controller, so a game that supports one still lets that person play.
- **The game doesn't see the Wii Remote the Classic Controller is plugged into**, so each person is one player, as with a real Classic Controller: a game that reads both kinds (Mario Kart Wii, Super Smash Bros. Brawl) doesn't count them twice. Where RiftWii can't open the game's HOME Menu for it (a game whose HOME Menu RiftWii doesn't find), the game sees the Wii Remote as a Wii Remote with nothing attached instead, so its own HOME button still works.
- **GameCube controllers stay GameCube controllers** with this choice: none of them plays as a Wii controller.
- **No adapter needed:** it works on a Wii U with no GameCube controller adapter.
- **No L + R + Z + Start on a Classic Controller:** its HOME does that job. Held together on it, those four buttons give the game L, R and Z only. GameCube controllers keep the combo.
- **No rumble** for that player yet.
- RiftWii reads the Classic Controller itself in most games, so it plays even while a game isn't reading its Wii Remotes. Either way needs the game's WPADSetDataFormat, with RiftWii's hook on it in place: without that, Classic Controllers stay the game's own. Where it finds the game's WPADRead once, at a place it can hook, it reads through that, and the log says "read through WPADRead". A WPADRead found twice, or one it can't hook, keeps Classic Controllers the game's own (the KPAD read below isn't tried then), and so does a WPADRead hook that doesn't go in. Where there's no WPADRead, RiftWii calls the game's KPAD read itself whenever the game hasn't for a moment, and the log says "read through the KPAD read". The games from 2006 with the first KPAD (Excite Truck, Wii Sports and others) are the exception: there Classic Controllers play in the Wii Remote choices above, but not as GameCube controllers, which hasn't been tried in any of those games. They stay the game's own, and the log says "Classic Controllers stay the game's own" with the reason. Either way it also needs the game's KPAD read and WPADProbe, with RiftWii's hooks on them, even where it reads through WPADRead: a game where RiftWii doesn't find one of them keeps Classic Controllers its own.
- **Where it's left out:** a game can have every function above and still not get this choice, or the Wii Remote forms above. A code build (a mod that brings its own codes, such as Project+) has no room for it. The games that clear the top of the main memory themselves (007: Quantum of Solace, Ghostbusters: The Video Game, Resident Evil 4) get it at the top of the second memory instead. A game that checks its own code (MetaFortress) gets no controller hook at all. `sd:/riftwii/boot.log` then says "Classic Controllers as GameCube controllers: off" (or "GameCube controllers as Wii controllers: off") with the reason, so check it when a Classic Controller doesn't play the way you picked.

## What it is, and what it isn't

**It is** a stand-in: the game sees a Wii controller that's connected, with its buttons, sticks and a pointer. Menus, walking, jumping, shooting and most button-based play work as they would on the real controller. The shake button gives a short, steady shake, which is what most "shake to do X" moves want (a spin, a punch, a roll).

**Rumble:** when the game rumbles a player's Wii Remote, the GameCube controller playing that player rumbles instead, on the adapter (its grey plug in), a Wii's own GameCube ports or a USB controller that has rumble. A game that makes its rumble softer by switching it on and off quickly gives the GameCube controller the same quick on and off, since its motor is only on or off. The motor is set once per controller read, so a pulse shorter than one read can be missed: on the adapter or a USB controller, between two of its reports; on a Wii's own GameCube ports, in a game that doesn't read GameCube controllers itself, between two of RiftWii's reads. It follows the Wii's own rumble setting, **GameCube rumble Off** in Settings and the game's own **Rumble** setting. If a pack or a start-up code changes the place where the game reads the Wii's rumble setting, RiftWii leaves this rumble out for that launch: the GameCube controller doesn't rumble, and the rest of the stand-in works as usual. A real Wii Remote keeps its own rumble, a WaveBird has no motor, and a Classic Controller gets none (its Wii Remote stays still, as it usually lies on a table or in a lap).

**It isn't** a full motion controller. A GameCube controller can't swing, twist or point the way a Wii Remote does, so:

- **Swings, throws and gestures** (Wii Sports' tennis and bowling, a pitch in Mario Super Sluggers, The Godfather's jabs) don't happen from the shake button. Each game reads its own motion in its own way. Giving those moves a button takes a pack made for that game, such as a controls pack with a recorded gesture (see [Writing a controls pack](#writing-a-controls-pack)).
- **The shake button shakes both hands at once**, the Wii Remote and the Nunchuk. A game that wants them shaken in turn (Donkey Kong: Barrel Blast's racing), or that has a move for each (The Legend of Zelda: Twilight Princess swings the sword with one and does the spin attack with the other), needs a layout that puts each hand's shake on its own button: a pack's or your own (see [The shake](#the-shake)).
- **The pointer moves from a stick**, so pointing is slower and less exact than a real Wii Remote. Fine for menus and most aiming, harder for fast pointer games.
- **Crash logs, mostly.** With a choice picked in **Controllers act as**, RiftWii's game crash recorder still saves crash logs, as the override's code now sits in the Wii's second memory area. The recorder is off when that code has to go back into the game's main memory instead, where some games (New Super Mario Bros. Wii) have no room for both (`boot.log` then says "Game crashes: not recorded: the GameCube controllers' stand-in uses that memory (its code is in MEM1 in this game)"). If a game crashes then, set it back to Default and turn off any pack that asks for a controller form (Default follows such a pack), then play to the crash again for a crash log for your report. Twilight Princess also keeps crash recording: its code stays in main memory and its working data stays at the top of the second memory. A disc image without its disc's BCA (a short mark some games check before they start) is another exception: the recorder's code is what gives the game that mark, so it stays, and it records crashes as usual. Apart from this setting, a code mod records no crashes while its own **Crash logs** switch (on its Mods page) is off: `boot.log` says "Game crashes: not recorded: crash logs are off for this code build" ("... for this code mod", with "BCA: answered by the crash recorder's blob, ... (crashes not recorded)", where the recorder's code still gives the game its BCA), and switching **Crash logs** on brings them back; changing **Controllers act as** doesn't. In Ghostbusters (which clears the top of main memory and cannot run code from the second memory), the recorder is off whatever this setting, as the GUIDE says; changing **Controllers act as** won't bring it back there.

Packs that bring their own GameCube controls (like quatric's controller patches, or packs made for one game) still work. When a pack you turned on brings its own controller code, it keeps the controls, and the launch screen says "Controls from a pack: 'Controllers act as' is off." You don't have to change the setting back. One exception: a pack that uses the game's own GameCube controller code without adding any of its own (quatric's Sonic and the Secret Rings patch, for example) isn't recognised, so for a game with such a pack, leave **Controllers act as** on Default. One more exception, with a GameCube controller adapter or a USB controller RiftWii has a mapping for plugged in (or the GameCube adapter setting On, so one can be plugged in during the game): a pack whose only controller code reads the GameCube ports straight from the hardware (like quatric's) sees just the Wii's own ports, so its controls can't reach the adapter or the USB controller, and RiftWii doesn't turn the override off for it. To play such a game on the adapter or the USB controller, pick a form in **Controllers act as** (or use a pack that asks for one): the override then plays it with that form's controls, not the pack's, and the launch screen says nothing. On Default with no form asked for, the override stays off.

Games that already support GameCube controllers don't need the override for GameCube controllers: leave them on Default. For Classic Controller players in a game that takes GameCube controllers but not a Classic Controller (Sonic Riders: Zero Gravity), pick **GameCube controller**, so the Classic Controllers play as GameCube controllers. Default still follows a pack you turned on that asks for a form, so to play such a game with its own GameCube controls, turn that pack off.

## Writing a controls pack

A controls pack gives one game better GameCube controls on top of the override: which Wii controller the game gets, which GameCube button does what, different buttons in different situations, and recorded motions (gestures) for moves a button can't fake. It's an ordinary Riivolution pack with two extra attributes and a text file, so no code is needed. Players can also write the same text file for themselves, without a pack.

### The pack

Two attributes on the pack's `<wiidisc>` line:

- `riftwii-controllers="sideways"` picks the Wii controller: `classic`, `nunchuk`, `sideways` or `pointing` (the choices in **Controllers act as**). With the pack turned on, **Default** follows it.
- `riftwii-layout="mygame-controls/layout.txt"` names the layout file, from the pack's own folder (beside its XML). A pack on a USB drive (on any of its partitions) or on a PC's RiiFS share finds it the same way. For a network pack, the layout the game uses and the gestures it names (from the `gestures` folder beside it) are copied when the game starts, into a folder of their own, `sd:/riftwii/riifs-controls/<PC>/`, apart from the pack's patches and saves, each layout with its gestures in a folder of its own, named for the layout's file plus a code from its path on the PC (so two layouts beside one `gestures` folder keep their own copies). They're replaced as a set: a gesture the PC no longer has is gone from the card too (the shared one is used), a layout the PC no longer has goes with its gestures (the built-in layout is used), and a copy that fails partway never leaves a new layout with old gestures (one that can't read the PC, or can't remove the old layout from the card, keeps the last set, but one that fails while writing leaves none). A launch that can't reach the PC uses the last set. The SD card ignores letter case, so two files on the PC whose paths differ only in case (`Swing.txt` and `swing.txt`) share one copy on the card: a pack must not rely on them being different. A layout over 16 KiB, or a gesture over 32 KiB, isn't copied.

Packs written before these names said `riftwii-gc-controllers` and `riftwii-gc-layout`, and those still work.

```xml
<wiidisc version="1" riftwii-controllers="sideways" riftwii-layout="nsmbw-controls/layout.txt">
	<id game="SMN"/>
	<options>
		<section name="GameCube controls">
			<option name="Y runs, A jumps">
				<choice name="On">
					<patch id="nsmbw-controls"/>
				</choice>
			</option>
		</section>
	</options>
	<patch id="nsmbw-controls"/>
</wiidisc>
```

The pack needs no patches of its own: an option that turns it on is enough. In the game's mods list, a pack with either attribute shows a GameCube controller picture after its name.

**A layout per choice.** A `<patch>` can carry `riftwii-layout` too, so one option can offer several layouts, each with the patches that go with it (button pictures for that controller, say). The layout used is the first chosen patch's that names one (options in order), else the one on `<wiidisc>`. The path is read from the pack's own folder, like the one on `<wiidisc>`, not from the patch's `root`.

```xml
<option name="Play on">
	<choice name="GameCube controller"><patch id="pictures-gamecube"/></choice>
	<choice name="DualSense (Cross jumps)"><patch id="pictures-dualsense-b"/></choice>
</option>
...
<patch id="pictures-gamecube" root="/nsmbw-controls/pictures/gamecube">...</patch>
<patch id="pictures-dualsense-b" root="/nsmbw-controls/pictures/dualsense-b" riftwii-layout="nsmbw-controls/b-jumps.txt">...</patch>
```

### The layout file

A plain text file (UTF-8, and Notepad's "UTF-8" or "UTF-8 with BOM" both work). The first line says which format it is. `#` starts a comment, and upper or lower case doesn't matter.

```
riftwii-layout 1
# New Super Mario Bros. Wii: Y runs (the Wii Remote's 1), A jumps (2)
[sideways]
y = 1
a = 2
```

- **One section per Wii controller:** `[classic]`, `[nunchuk]`, `[sideways]`, `[pointing]`. Only the section for the controller the game gets is used, so one file can serve several.
- **Buttons:** a GameCube button on the left (`a`, `b`, `x`, `y`, `z`, `start`, `l`, `r`, `up`, `down`, `left`, `right`), the Wii buttons it presses on the right, by comma (`y = 1, 2` presses both). The Wii Remote's are `a`, `b`, `1`, `2`, `plus`, `minus`, `home`, `up`, `down`, `left`, `right` (named as the Wii Remote is held upright, so in `[sideways]` the screen's left is the Wii Remote's `up`). `[nunchuk]` adds the Nunchuk's `c` and `z`, and the Classic Controller's are `a`, `b`, `x`, `y`, `l`, `r`, `zl`, `zr`, `plus`, `minus`, `home` and the D-pad. `none` gives a button nothing.
- **Sticks:** each Wii controller gives the two sticks two jobs (the tables above). `stick = <job>` or `cstick = <job>` swaps them: `[classic]` has `left` and `right`, `[nunchuk]` `nunchuk` and `pointer`, `[sideways]` `dpad` and `tilt`, `[pointing]` `pointer` and `tilt`. Excite Truck steers with the control stick with `stick = tilt`.
- **Anything the file doesn't name** keeps the override's own button.

### The shake

In the Wii Remote sections, `shake` on a button shakes the Wii Remote while it's held, as the override's own shake button does. In `[nunchuk]` it shakes both hands together, and two more words shake only one of them:

- `shake remote`: only the Wii Remote.
- `shake nunchuk`: only the Nunchuk.

```
# The Legend of Zelda: Twilight Princess
[nunchuk]
x = shake remote               # swings the sword
r = shake nunchuk burst 20     # the spin attack (R is no longer the Nunchuk's C)
```

The `burst 20` (see the options below) is there because the game takes no notice of a very short shake of the Nunchuk: without it, R has to be held for a moment, and a quick tap does nothing.

Each hand shakes on its own, so one can start while the other still shakes. The other sections have no Nunchuk: there `shake remote` is the same as `shake`, and `shake nunchuk` is skipped.

Three options tune the shake for the whole layout, both hands:

- `burst <frames>` (1 to 120): each press plays that much shake, even a quick tap. Held, it comes again after a short rest. A press during a burst plays one more burst after it, and further presses during the same burst are dropped. For games that want one clean shake per move.
- `speed <shakes a second>` (2 to 30).
- `strength <g>` (1.0 to 5.0, one decimal, and the override's own is 3.4).

The options go after the hand, if the line names one (`shake nunchuk burst 11`), on a line in the plain section (`[sideways]`), not in a `[sideways when ...]` section.

```
[sideways]
r = shake burst 11 strength 3.0
```

### Different buttons in different situations

A **context** is a situation with its own buttons: while a button is held (a chord), or while a value in the game's memory says so (a menu, a vehicle, a boss).

```
context throw = held b                 # Wario Land: Shake It!'s aimed throw
[sideways when throw]
stick = tilt
```

- `context <name> = held <button>[, <button>...]` matches while any of them is held. The control stick pushed past half way counts too: `stick-left`, `stick-right`, `stick-up`, `stick-down`.
- `context <name> = u8 0x80400000 == 2` matches a byte in the game's memory (`u16` and `u32` for two and four bytes, `!=` for "not", `& 0x10` for "any of these bits set", at least one bit). `u16 [0x80401000] + 0x24 & 0x10` follows a pointer first. Finding these addresses takes a memory search in Dolphin.
- A `[<controller> when <name>]` section changes only the lines it names. At most four contexts are kept, and the first that matches plays, otherwise the plain section.

### Gestures

**Experimental.** Gestures are new: no recorded gestures come with RiftWii yet, and recording one and playing it back hasn't been tried on a real console. Expect to adjust a recording before a game accepts it, and report what you find.

A gesture is a short recording of a real Wii Remote motion (a tennis swing, a bowling throw), which a button plays once per press:

```
[pointing]
a = gesture forehand
```

- Its file is `gestures/forehand.txt` in the pack's folder (beside the layout file), or RiftWii's shared one, `sd:/riftwii/gestures/forehand.txt`. The pack's wins.
- A file starts `riftwii-gesture 1`, then `device remote` (or `nunchuk`, or `both`), `rate 200` (moments a second) and optionally `loop` (held, it plays again), then one line per moment: the accelerometer's x, y and z in thousandths of a g, as the game's own Wii Remote library reports them (a Wii Remote lying flat, buttons up, reads `0 -1000 0`. `both`: the Wii Remote's three, then the Nunchuk's).
- At most eight gestures a layout, and a gesture at most 400 moments and 4 seconds long. All of a layout's gestures share 16 KB of motion: each moment takes 6 bytes for one device and 12 for `both`, so four long `both` gestures don't all fit, and the log says which one was skipped. Gestures are recorded from a real Wii Remote rather than made up: games check motion closely, and made-up curves rarely pass.
- **Recording one** takes RiftWii's recording build, made from the source (`make -f Makefile.wii TEST=1 RECORD=1`, and it's never a release). With **Screenshots** on in Settings, play the game with a real Wii Remote, make the motion, then hold 1 and press HOME: instead of a screenshot, that saves the Wii Remote's last few seconds of motion. The next time the recording build starts, it puts the file in `sd:/riftwii/motion/<game ID>-NNNN.txt`, and `python tools/gesture_trim.py <that file> --name forehand -o forehand.txt` finds the motion in it, shows its strength over time, and writes the gesture file (`--start` and `--end` pick the part by hand).

### The player's own file

`sd:/riftwii/layouts/<game ID>.txt` (or the first four characters of the ID, for every version of the game) is read over the pack's file, line by line: a line it has replaces the pack's same line, and everything else stays. It works without a pack too, with the controller picked in **Controllers act as**.

### Testing it

Mistakes never reach the screen: a line RiftWii can't use is skipped, and `sd:/riftwii/boot.log` says which file, which line and why (also for the player's own file). The log also names the files used, the contexts and the gestures loaded. Check it after every change.

## A few things RiftWii does for you

- The screen doesn't dim while you play: moving a GameCube controller counts as using the Wii Remote for the Wii's Screen Burn-In Reduction. That needs RiftWii to find the game's own dimming reset, which it has in every game checked so far; `sd:/riftwii/boot.log` gives its address, and where none is found (0) the screen can still dim.
- Most games that ask the Wii Remote for its battery are told it's full; a few still show a low-battery message (they're in the games list).
- If a game has no GameCube controller code of its own, RiftWii reads the controllers for it: on the adapter, and on a Wii's own GameCube ports.

## Helping test

We need to know how each game does. To report one:

1. Use the latest RiftWii (or the test build linked in the issue you're answering).
2. Pick the game's controller in **Controllers act as**, with every mod off unless you're testing a pack.
3. Play for a while: the menus, a level or match, any move the game teaches early on.
4. Open a report with the **Controller override: a game report** form on the project's Issues page. It asks for the game, its ID (on the game's page), the choice you used, how far you got and what didn't work.
5. If you can, attach `sd:/riftwii/boot.log` from that launch; it names what RiftWii found in the game.

Reports go into [CONTROLLER_OVERRIDE_GAMES.md](CONTROLLER_OVERRIDE_GAMES.md).
