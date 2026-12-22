# Testing RiftWii

This is the full test plan for a release. It covers what changed
lately and the basics that must keep working. Please don't try to do all of it in one go: pick
the sections that match what you have (a disc, a USB drive, mods, a Wii U,
a GameCube adapter, another loader) and go through those.

Each step says what should happen. When something else happens, that's
a result worth sending. Steps marked **(Wii)** or **(Wii U)** need that
console; everything else is worth trying on both.

## Before you start

1. Put the release zip's `sd-card` folder on your SD card (and
   `usb-drive` on your USB drive if you use one), replacing the old
   files. Or let RiftWii update itself (that's a test too: section 2).
2. Games on the SD card or a USB drive need d2x cIOS v11 beta3 or newer
   in 248 to 252 (249 and 251 are the usual ones). Discs work without one.
3. Note your console: Wii or Wii U, region, and your cIOS slots. A
   problem report lists them for you.

## How to send results

Problem reports need no computer, and you don't need to take out your
SD card:

1. In RiftWii, go to **Settings > Help > Send a problem report**.
2. Scan the QR code with your phone, or copy the link it shows.
3. Post the link with a line on what you did and what happened.

After a failed launch or a crash, RiftWii offers the report by itself at
the next start: press A. If the upload fails, the report is saved as
`sd:/riftwii/report.txt`.

For things that worked, a short "works" with the game, where it ran from
(disc, SD, USB, RVZ) and your console is just as useful.

## 1. Start-up and Home

- [ ] **Packed start-up.** `boot.dol` is now packed and unpacks itself
  when it starts. Start RiftWii once from the Homebrew Channel and once
  from the RiftWii channel, on a Wii and on a Wii U. Each should reach
  Home, with no red screen. Also check a warm restart (a launch that
  fails and comes back) and a game's return to RiftWii. A red screen
  means the DOL did not unpack: say where you started it from.
- [ ] **Clean install.** Copy the zip's `sd-card` folder over your old
  files. Settings, play history, covers, mods and games stay.
- [ ] **First start on a fresh card.** Delete `sd:/riftwii/settings.txt`
  and `sd:/riftwii/tutorial_done.txt`. The tutorial shows once, and the
  Disc Channel question is asked once. Settings > Tutorial shows it again.
- [ ] **What's new** pops up once after an update, and Settings > What's
  new shows it again.
- [ ] **No SD card.** Start RiftWii without one: it says so, and Try again
  works once you put the card in.
- [ ] **Views.** Press 1 (Y on a Classic Controller) to cycle All, the
  drives and Favourites. Settings > Home tiles: Covers, Names, Channels and
  the Shelf. Each one shows your games, and the page turns (Minus and
  Plus) slide.
- [ ] **Shelf**: the box spines, box art in 16:9, and the disc drive's box
  with its disc whole (Wii).
- [ ] **Channels view**: the games' own banners and icons, with their
  banner sound when you open one; the arrows switch banners.
- [ ] **Game page box.** On a game's page, A on the box shows it up close. If the full box art is there, Down turns it over to its back.
- [ ] **About page rating.** A game's About page shows the age rating board's own mark (ESRB, PEGI, CERO, GRAC, GSRR) where there is one, else the rating text.
- [ ] **Letter jump.** B on Home (L on a GameCube controller) jumps to
  the next letter. Sorting puts "The Legend of Zelda" under L.
- [ ] **Genres.** Hold B on Home (L on a GameCube controller) and press
  Down: a list of the games' genres shows, holding Down scrolls it, and
  letting go of B shows only that genre's games, its name under the
  clock. Every genre at the top of the list shows them all again.
- [ ] **Search.** The search button (top right; Z on a GameCube
  controller, ZL on a Classic Controller): Home filters as you type, the
  box above the keyboard names the first matching games, and the count is
  right. Cancel brings the whole list back.
- [ ] **Home notices** (an update, a sent report) pop up once, not every
  time you come back from Settings.
- [ ] **Clock.** Settings > Clock: Automatic, 12-hour and 24-hour.
- [ ] **Menu font.** Settings > Menu font: Wii Menu (the console's own
  font, read from the NAND) and RiftWii's. Japanese and Korean menus use
  the Wii Menu's font.
- [ ] **Languages**: English, French, Spanish, Italian, Portuguese,
  Japanese and Korean menus have no English left over in the screens
  you use.
- [ ] **Aspect ratio** (Settings): 16:9 and 4:3 menus, on a Wii U's TV
  and a Wii's.
- [ ] **Themes** (Settings > Theme): Default, Midnight, Bookshelf and
  Indigo, each with its own colours and pictures (and music, where it has
  some). Theme updates come with app updates.
- [ ] **Transitions**: opening a game, Settings and a channel zooms and
  slides smoothly, with no freeze.
- [ ] **Menu music and sounds** (Settings): on and off, Normal, Quiet
  and Off.
- [ ] **Pointer.** The Wii Remote's pointer is steady, also tilted. With a
  Classic Controller or a GameCube controller plugged in, pressing its A
  while the Remote points clicks where the Remote points.
- [ ] **Rumble**: the Wii Remote rumbles lightly when the pointer goes over a button.
- [ ] **Balance Board** paired: the menu doesn't crash or hang.
- [ ] **Dimming.** Leave the menu alone: it dims when the console's
  screen saver is on, and wakes up on any button.
- [ ] **Menu screenshots.** Hold 1 and press HOME on a Wii Remote. A PNG
  appears in `sd:/riftwii/screenshots`.
- [ ] **Home view change.** On Home, press 1 and 2 together on a Wii
  Remote, 1 first and then 2 first: Home steps to the next of Settings >
  Home tiles, on the same game, and neither the view list nor Settings
  opens. When let go, 1 alone still changes which games Home shows, and
  2 alone still opens Settings.
- [ ] **Home on a pad.** With a GameCube controller (a Wii port and the Wii U adapter), a Classic Controller or Wii U Pro Controller, and the Wii U GamePad (only in a Wii VC inject, see GUIDE.md): Y and Z (GameCube), Y and X (Classic, Pro) or X and Y (GamePad) together step to the next view as 1 and 2 do; alone, each still opens the view list or Settings when let go. In the Covers view, pointing at a cover with the stick, Y or Z (GameCube) or Y or X (Classic, Pro) shows it up close. B (GameCube) or ZL (Classic, Pro) held about a second starts a game at random; a short press still opens the search when let go, and B still puts back a game being moved.
- [ ] **HOME Menu** in RiftWii: Homebrew Channel, Wii Menu, Priiloader (or
  Restart where Priiloader is not installed: the console restarts) and
  Power off.
- [ ] **Power button**: the console's and a Wii Remote's turn the Wii off.
- [ ] **Look for games again** (Settings) finds a game you just copied.
- [ ] **Two USB drives** (Wii U: a drive in each port, or port 2 alone):
  the menu and the game read the drive with the games.
- [ ] **Credits and license** (Settings) opens and scrolls.

### Background file transfers

Use a trusted network and disposable files. See [Transfer files over
FTP](GUIDE.md#transfer-files-over-ftp) for the connection settings.

- [ ] Select **FTP** on Home. Cancel the first-use warning and check that
  FTP stays off. Confirm it and check that the server starts without
  leaving Home. Point at the button to see the address and port. Stop it
  with one click, then start it again with one click. Check that **Settings
  > Online > FTP server** still opens the full menu and its switch shows
  the same state. Both routes should respect the Settings PIN. On a fresh
  card, SD and USB access, deletion and replacement start on. FTP,
  automatic startup, password protection, both log options and NAND
  writing start off. The warning should mention anonymous replacement
  and deletion.
- [ ] Connect anonymously. Copy a file to SD and one to a mounted FAT32
  USB drive while browsing Home. Download both and compare the bytes.
  Upload a mod XML and check that Home finds the pack without a restart.
- [ ] On a fresh card check port 21 under **Advanced settings**. A saved
  port should survive a restart. Try an unavailable port and check the
  failure message. Turn off both drives and check the startup message.
  Check that the top right of the FTP screen shows the Wii's IP and port
  when the server is ready, and that the address clears when FTP stops.
  In File Manager Plus on Android, open the root and browse both drives.
  Try passive and active mode where the client offers them. Check the
  time and client IP in **Live activity** and the saved log.
- [ ] Compare **Live activity** with **Launch screen** set to **Log**.
  Check the banner, log panel, spacing and bar at 4:3 and 16:9. Transfer a
  long filename and one with accents. Check that the time, client address
  and event remain readable. Press **A** to read a wrapped entry.
  Scroll up while new events arrive, including past 64 events. The selected
  entry should stay in view while it is still in the history. Try the
  pointer arrows and **Left** and **Right**. At the newest entry, the log
  should follow incoming events. Clear the view, transfer again, and check
  that the saved log still contains the earlier entries. Back out and reopen.
- [ ] Check **Live activity** during an upload and a large
  download. The file bar should move during an upload without guessing
  its size. The session total should keep earlier files as the next one
  starts. Check the counts after clearing the display, listing a folder
  and disconnecting. Failed transfers and folder listings should add
  nothing to the completed totals. Restart FTP to reset the totals.
- [ ] In FileZilla, list the root with **PWD**, **TYPE I**, **PASV** and
  **MLSD**. Check that both drive names appear without a connection reset.
  With SD and USB enabled and mounted, run
  `python tools/dolphin/ftp_listing.py <Wii-IP> --expect sd usb`
  on the same network. The script checks the 29 listing bytes, the end
  of the data connection and the 226 reply separately. Omit `--expect sd usb`
  for an SD-only test. Add `--user <name>` for password protection.
- [ ] While FTP is running, try changing the port. Dismiss the warning,
  turn FTP off and on, and repeat. Check that the menu still responds
  and a client can list the drives after every restart.
- [ ] Keep three clients signed in and idle, including one sending keepalive
  messages. Connect a fourth and upload a file. Repeat without restarting
  FTP. Leave a transfer stalled for 15 seconds, then try another upload.
- [ ] Leave a passive upload waiting for its data connection. From a
  second login, list the drives and upload another file before the first
  request times out. Retry on the original login after its 425 reply.
  The failed request should leave any existing file untouched.
- [ ] Keep a browser login idle for 71 seconds. From a new connection on
  the same device, replace a disposable file with replacement enabled.
  Wait for the two-minute idle timeout, reconnect and upload again.
- [ ] With only one login, send PASV and MLSD, wait three seconds after
  the 150 reply, then connect to the announced port. Check that the log
  shows two socket numbers for that port and the listing ends with 226.
  Add `--retry` to the listing script above to exercise both orders.
  Repeat with EPSV.
- [ ] Check live activity. Turn on **Advanced settings > Save FTP logs** and check that a full
  log moves to `ftp.old`. Neither log should contain login credentials.
- [ ] With both FTP logs and another log on the test SD card, check that
  `/sd/riftwii/logs` is hidden. Cancel **Advanced settings > Share FTP logs**
  and check that it stays off. Confirm the warning and start FTP from the
  same menu. Only `ftp.log` and `ftp.old` should appear in that folder.
  Download both with anonymous login, then with password protection on.
  Check that uploads, deletion and replacement there fail even when
  enabled elsewhere. Turn off **Save FTP logs** and check that existing
  logs remain available. Turn off sharing or SD access and check that
  both the folder and direct downloads are blocked.
- [ ] Replace and delete disposable files without changing the defaults.
  Disable both permissions and check that they stay off after a restart.
  Cancel each warning, then enable each separately. Enable a password and
  check that anonymous login is refused. Cancel **Restore FTP defaults**,
  then confirm it. Check that only FTP settings reset, the login fields
  disappear, FTP stays off and the next start asks for confirmation.
- [ ] Check **Advanced settings > Allow NAND writing**. It should require a
  password and confirmation. Use only a backed-up, disposable disc game
  save if testing writes. Check that system files are hidden and that
  stopping FTP switches NAND writing off.
- [ ] Point at Home's FTP button during an upload and a download. Check
  that the amount received or percentage updates beside the stop action.
  Launch a game during an upload. Let the transfer finish, then repeat
  and choose **Stop**. Check that the first file is complete, the cancelled
  transfer left no partial file, and the server stopped before each launch.

## 2. Updates

- [ ] **Check for updates** offers the newest release and nothing
  older. The update shows its progress and RiftWii restarts into the new
  version.
- [ ] **Offline**: with no network, the start-up check gives up after a
  few seconds and the menu works.

## 3. Discs

- [ ] **A retail disc with nothing on.** It boots as from the Wii Menu.
- [ ] **Disc Channel tile** (Settings > Disc Channel): the tile shows the
  disc's banner and starts it.
- [ ] **A disc with a pack on the SD card** (Newer Super Mario Bros. Wii,
  a Mario Kart Wii mod, a Super Mario Galaxy 2 pack).
- [ ] **A disc with a pack on the USB drive** (Retro Rewind).
- [ ] **Burned discs** (early Wiis) and **a USB DVD drive**.

## 4. Games on the SD card or a USB drive

- [ ] **WBFS and ISO** on FAT32 and NTFS, in `wbfs/` and `games/`.
- [ ] **RVZ images** on the SD card and a USB drive: a few games of
  yours, nothing on. Resident Evil 4 from an RVZ (fixed in 2610-213).
- [ ] **Game cIOS on Automatic**: boot.log lists your d2x slots and says
  which one it picked. Also try a fixed slot.
- [ ] **d2x version check**: with a d2x older than v11 beta3, RiftWii says
  so in the menu (once per session for v11 beta1/beta2).
- [ ] **Saves on the SD card** (game page, Saves: SD): the game saves and
  loads its save from `sd:/riftwii/saves`. Do it for a game on the SD card
  and one on USB, on d2x 249 (base 56) and 251 (base 58). boot.log says
  whether d2x's emulation or RiftWii's own save code kept it. USB games
  with SD saves on d2x 249 start again (fixed in 2610-251).
- [ ] **New Super Mario Bros. Wii from the SD card on a Wii's d2x 249**
  (with and without Newer): it boots (fixed in 2610-208).
- [ ] **Leaving a game** with Reset: back to RiftWii, then start another.
- [ ] **A USB 3 drive on a Wii U** and **a drive bigger than 1 TB**: no
  stall before a USB game starts.

## 5. Mods

- [ ] **Packs on the SD card**: Newer, a Galaxy pack, a Mario Kart Wii
  pack (Retro Rewind, MKWii Deluxe) with their options.
- [ ] **Pack names**: the Mods page shows the name the pack's author gave
  it, and the file's name when you highlight it.
- [ ] **A mod with nothing picked**: Start offers to turn it off and start
  the game.
- [ ] **Riivolution's Ocarina XML** (a pack for every game) doesn't mark
  every game as modded.
- [ ] **Packs on the USB drive** with a game on USB, then with a disc.
- [ ] **Retro Rewind from USB** with a game on USB: the SD card stays
  usable (the cIOS is picked for it).
- [ ] **Saves**: NAND, Separate and Fresh start on a modded game.
- [ ] **Just Dance mods**, **Metroid: Other M Redux**, and other big
  packs (RiiMajor).
- [ ] **A missing pack folder**: RiftWii refuses with a message.

## 6. Code builds, SD images and cheats

- [ ] **Project+, PMEX Remix and REX** from the SD card, with Brawl from a
  disc, the SD card and USB.
- [ ] **SD images** (Brawl's Mods page, Make an SD image... under the build): the
  progress bar runs, the image works in game, making it again keeps the
  old one until the new one is whole. A build with thousands of files
  takes seconds to plan, not minutes.
- [ ] **A build inside an image** shows up as a code build and starts
  (Project+ from `pplus.raw`).
- [ ] **Cheats.** On a game page, Cheats downloads the list. Pick a few
  and play. Codes with values ask for them on a keypad; a code you
  merged from another file stays.
- [ ] **One game's cheats and settings don't carry over** to the next
  game you open.

## 7. Picture and language

- [ ] **Picture width, Deflicker, Black borders** on a few games.
  Mario Super Sluggers keeps its own picture whatever they say (fixed in
  2610-213).
- [ ] **Video mode**: NTSC, PAL 60, PAL 50, 480p and The console's.
- [ ] **Region video fix** on a game page, for a game from another region.
- [ ] **Game language**: another language the game has.

## 8. Online, the Message Board and RiiTag

- [ ] **Online server**: Wiimmfi and WiiLink in Mario Kart Wii, plain and
  with a pack. Games that never went online say "No online play".
- [ ] **Message Board**: after playing, the Wii Menu's Message Board lists
  the game.
- [ ] **RiiTag** (if you have one): the tag shows the game you started.

## 9. The RiftWii channel

- [ ] **Install** it with the RiftWii channel app, on a Wii and on a Wii
  U. It shows its 16:9 splash and starts RiftWii.
- [ ] **Return to RiftWii**: in a game, HOME > Wii Menu brings you back.
  Known issue (#62): some games freeze or go black there; list which ones.
  Settings > Wii Menu button: Wii Menu sends you to the real Wii Menu.

## 10. Other loaders

- [ ] **USB Loader GX** with the build that hands launches to RiftWii.
- [ ] **WiiFlow**: a plugin that starts RiftWii with a launch file
  (docs/HEADLESS.md, "A WiiFlow plugin"), for a USB game and for Brawl
  with `code_build=Project+`. With the game on USB, boot.log shows the
  drive found, also when the plugin had the drive mounted.
- [ ] **launch.txt**: the same lines in `sd:/riftwii/launch.txt`, then
  start RiftWii from the Homebrew Channel. The file is deleted.

## 11. GameCube controllers

- [ ] **Wii GameCube ports** in the menu and in games.
- [ ] **Wii U GameCube adapter** (Settings > GameCube adapter, Check the
  GameCube adapter, Check each cIOS): in the menu and in SD and USB games,
  front and back ports. On Automatic, a USB game on a Wii U now starts on
  the base-58 d2x (usually 251) with the adapter on: try a few games
  besides Brawl. Games the adapter breaks keep it off with a boot.log
  line.

## 12. Problem reports and crashes

- [ ] **Settings > Help > Send a problem report**: the link opens and the QR code
  scans.
- [ ] **A crash**: the crash screen shows, and the next start offers the
  report, with `gamecrash.txt` for a game crash.
- [ ] **Offline**: the report is saved as `sd:/riftwii/report.txt`.

## 13. Games with their own fixes

From a USB drive or the SD card where you can:

- [ ] **Kirby's Return to Dream Land**: past the Wii Remote screen.
- [ ] **Super Smash Bros. Brawl**: load a stage.
- [ ] **New Super Mario Bros. Wii**: play a few minutes.
- [ ] **Rhythm Heaven Fever**: past its first screens.
- [ ] **Resident Evil 4**, also from an RVZ: GameCube controllers work.
- [ ] **Wii Fit Plus** with a Balance Board.
- [ ] **Metroid Prime Trilogy** with a cheat on, inside one of its games.

### Rock Band 3 with one DLC song (Dolphin)

Use a Rock Band 3 pack that lists DLC songs, such as Rock Band 3
Deluxe, with one DLC song in its XML: **Bohemian Rhapsody (Queen)**.
Dolphin is the only way to try a console whose owned-DLC list is not the
game's, short of a Wii with the same files. The pack's folder must hold
the title's own `title.tmd` beside its `NNN.bin` files: its records say
each content's ID, type and size. The game's own SD backups (the `Bk`
header) stop the launch by name, and a file that is not a U8 archive is
served with a note in `boot.log`.

- [ ] **Start** the pack on the SD card, open Rock Band 3's song list:
  Bohemian Rhapsody is there with its chart and plays its audio. This
  item decides it: a song that is listed but won't play needs looking
  into, whatever the counters say. Encrypted data reaching the game is
  one cause, a read that failed on the card another: while the game
  runs that is in the card log (its refusals and short reads), since
  `boot.log` stops before the game starts and only has what failed at
  the launch.
- [ ] **Leave through the game**, not Dolphin's stop button: its own Reset
  or Return to RiftWii, so the card log gets written (a switch-off
  leaves no DLC line).
- [ ] **Card log**: before the run, move or delete
  `sd:/riftwii/cardlog.txt`, since the menu adds to it and an older DLC
  line would look like this run's. After returning to RiftWii, read the
  new `sd:/riftwii/cardlog.txt`; no new entry means this run wrote none. The menu writes it from
  `sd:/riftwii/cardlog.bin` (version 2) when it starts, and clears the
  `.bin` sector then, so copy the `.bin` before that start if you want
  it. The text carries the `DLC: N content request(s) the card answered,
  …` line, N counting every request the card answered for the pack
  (repeats and the title's metadata included, so not a count of songs;
  the line has no song name), with no refusals or short reads. The line
  can't tell plain files from encrypted ones.
- [ ] **Report**: Settings > Help > Send a problem report carries the card
  log's text (`sd:/riftwii/cardlog.txt`) as a file, with the same DLC
  line and counts, so it shows whether the card answered; the song
  playing is what shows the files reached the game as they were.

## 14. GameCube games

Super Mario Sunshine as `sd:/games/GMSE01/game.iso` with Super Mario
Eclipse's patch in `sd:/riftwii/patches`, and any other GameCube game in
`sd:/games/<ID>/game.iso`. After each launch, keep `sd:/riftwii/boot.log`
and `sd:/riftwii/gc/trace.bin`.

- [ ] **Home**: GameCube games have the GC badge; Eclipse has BUILD until
  it is built; Settings > Games from > GameCube lists only them; search
  "gc" finds them.
- [ ] **Build**: Eclipse's page says Build and play; the Build box shows
  both covers; building shows the time left; Stop asks, B twice keeps
  building; the game starts once built, and Play starts it at once next
  time.
- [ ] **Controls**: the controls card shows once before the first start,
  with the controllers connected; a Wii Remote (sideways), a Nunchuk, a
  Classic Controller and a GameCube controller in a Wii port all play.
- [ ] **Sound and music**: in-game sound and the disc's streamed music.
- [ ] **Memory card**: save in the game, restart it, the save loads; the
  Saves tile lists it with its icon; copy it out as `.gci`, delete it,
  add it back; Options > Memory card > Shared uses `shared.raw`.
- [ ] **Named memory cards**: Options > Memory card on to a named card
  opens Named cards; New card makes one (`cards/named/<name>.raw` at the
  game's start), a second game picked onto it sees the first one's save,
  its backups go to `backups/named/<name>`, Restore an older save puts one
  back, and Other kinds of card switches to the kind its note names.
- [ ] **Leaving**: hold HOME for two seconds (HOME and - on a Wii Remote
  alone; L, R, Z and Start on a GameCube controller, which leave nothing
  with Settings > Games > Leaving a game on HOME only), just after saving:
  Settings > Return to: RiftWii goes back to the RiftWii channel (the Wii
  Menu without it), Wii Menu to the Wii Menu; the save is there next time.
- [ ] **A crash** (with the test build, `make -f Makefile.wii TEST=1`, as
  the release build ignores these switches: `sd:/riftwii/gc/test/crash` makes one 600 pad reads in;
  `sd:/riftwii/gc/test/crashblack` makes it on a blanked screen, as in a game's
  first moments): the blue screen shows "The game stopped.", the register
  dump (the exception, SRR0 to DAR, R0-R31, the callers, the game's ID and
  the version) and the hint, on the TV and straight at 4:3 and 16:9; HOME
  or A goes back (to the Homebrew Channel when it started RiftWii), the
  next start offers the report. In Dolphin, `sd:/riftwii/gc/test/leave` as well
  takes A as pressed after twenty seconds.
- [ ] **Options**: Disc reads Fast loads sooner; 480p on a component
  cable (the game asks first); 16:9, picked for the game or as Settings'
  aspect (Default does not follow the Wii's TV for GameCube games yet),
  widens the 3D with the 2D stretched: check the colours match 16:9 off
  (inverted colours were seen once, in Super Mario Eclipse on a Wii), and
  that a TV set to 4:3, zoom or pillarbox shows the picture squashed, as
  expected; Super Mario Sunshine's row is dimmed, Not for this game; a PAL
  game's language changes its menus.
- [ ] **Packs**: Luigi's Mansion with a pack that changes a file.

## 15. WiiWare and Virtual Console channels

- [ ] **Copied NAND (Wii or Wii U)**: start an N64 game from an SD NAND
  folder, with IOS set to Automatic. Keep the boot log. With bases 38,
  56, 57 and 58 installed, a base that reads SD should be chosen before
  base 38, even when the title asks for IOS9 (#437).
- [ ] **Tickets (Wii or Wii U)**: try a copied-NAND N64 title that used to
  stop with invalid ticket (-1029). The log should record the installed,
  synthetic and, if needed, generic ticket answers. If accepted, check
  that the game starts, saves and loads its save, and its extras work.
- [ ] **System fallback (Wii or Wii U)**: if all loader identities are
  refused, the log should say it is trying the Wii's own launch with
  d2x's NAND emulation active and without RiftWii's extras. Check that
  the title starts and keeps its save in the copied NAND. Keep the log
  if the Wii's launch also returns an error.
- [ ] **Other channels**: check a WiiWare game from the same copied NAND
  and a channel installed on the Wii itself. Both should still start and
  keep their saves and extras as before.

Dolphin cannot run d2x: it cannot confirm the copied-NAND cases above.
An isolated run with the ES_Identify test patch can check that the direct
real-NAND path still reaches a game's title screen and reads its contents.
The patch skips ticket checks, so it cannot prove any ticket retry works
on a console.

## Known issues

- Some games freeze or go black after HOME > Wii Menu instead of going
  back (#62): Animal Crossing: City Folk, Captain Rainbow, Epic Mickey,
  Super Mario Galaxy and Wii Fit Plus so far. Set Settings > Wii Menu
  button to Wii Menu meanwhile.
- The pink bar in the Kirby games with width 720 and borders removed
  (#13), and Black borders: Remove all in some games (#15).
- CTGP-R started from RiftWii (use the Homebrew Channel).
