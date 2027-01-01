# Save states (GameCube games)

A save state keeps the whole running game in a file on the SD card and puts
it back later, at that very moment. It is a per-game option, off by default:
the game's Options > **Save states**.

In the game, with any controller that gives it L, R and Z:

| Held together | What it does |
| --- | --- |
| L, R, Z and Down on the +Control Pad | saves the state |
| L, R, Z and Up on the +Control Pad | goes back to it |

The C-stick down or up counts as well. That is what the +Control Pad of a Wii
Remote with a Nunchuk is, whose C, Z and - buttons are L, R and Z.

The game stands still for a few seconds with a bar near the bottom of the
screen. White is work under way (a save fills the bar; a load fills it while it
checks the file, and shows it full until the saved picture takes its place) and
green a finished save. Red means
it did not work: the game goes on as it was, and the next start of the game
writes the reason to the log (see "What the log tells").

There is one state per game, `sd:/riftwii/gc/states/<game ID>.state`. The file
is 41 MB from the start, made the first time the game starts with the option
on, because nothing can make a file longer while a game runs.

A few mods made for the Wii also use its extra memory (MEM2), which a
GameCube does not have. RiftWii empties what it leaves of that memory before
the game starts, so a save can tell. The first save of such a game shows the
red bar once: its state needs a file of 72 MB, which the next start makes.
From then on the extra memory is a part of the state.

## What fits a state

- **The same start.** A state holds RiftWii's own code inside the game too. It
  only loads into a game started with the same RiftWii version and the same
  options, mods and cheats that change its code (`GcStateStart` in
  `gcnative.cpp`). Otherwise the bar turns red. One thing it cannot notice is
  a mod file replaced by another of the same size.
- **A finished file.** The file's header is cleared before a save and written
  last. If the console is switched off meanwhile, there is no state, rather
  than half of one. Every block has a checksum, and a load checks them all
  before it touches the game: a damaged state is refused with the red bar, and
  the game goes on.

It is always off in RiftPlay, whatever the option says: loading a state would
take one console back and leave the others where they are. Wii games have no
save states at all, so Mario Kart Wii and its online play never do.

It is also off for LAN play, Triforce games, games built on libogc, and
real memory cards.

## Memory card saves are safe

A state does not contain the memory card, and loading one never undoes a save.
But the game that comes back remembers the card's directory as it was, and
would write that old directory over newer saves. So when the card's contents
are not the ones the state knew, RiftWii tells the game that the card was
pulled out, as the console does. The game then reads the card again before it
uses it. Some games show their "no memory card" message once.

## What the log tells

A game cannot write to RiftWii's log, so it leaves notes in two sectors of its
state's file (`gc_statelog.h`). The next start of the same game writes them to
`sd:/riftwii/boot.log`, where they start with "the last time this game ran with
save states":

- The last eight saves and loads: when, how each ended and why, how long it
  took, and what it waited for. One that never came to an end is named too.
- How the game went on after each: for how long it was seen, and how long it
  read no controller or drew nothing. The notes are written half a second, 1,
  2, 5, 10 and 30 seconds after an action, then once a minute, and when the
  game is left through RiftWii. If the last note is not the leaving one, the
  console froze, was switched off or was reset.
- Where the game stood, once it had read no controller or drawn nothing for
  5 seconds, and again at 30: what it ran, its threads and who called them,
  and the graphics chip. A long loading screen gets there too.

The notes come from RiftWii's heartbeat, an alarm twice a second. A game that
hangs with its interrupts off stops that as well: then the notes just end.

## How it works

`runtime/gc/gc_state.h` (format, buttons, checks), `gc_state_game.h` (inside the
game), `gc_pack.h` (packing), `gc_list.h` (where the
graphics chip stands in its command list), `gc_statelog.h` (the log), `gc_state_switch` in `gc_entry.S` (the
processor), and `prepare_gc_state_file` in `plugins/gamecube/gcnative.cpp` (the
file). `tests/gcstate_tests.cpp` covers what does not need a game.

1. **The moment.** The combo is looked for in the PADRead hook, so the thread
   that reads the pads is the one running and every other thread's registers
   are in memory. The state waits until no disc, SD or memory card work is
   under way, the graphics chip has finished what it was given (or stands where
   the game told it to stop), and the DSP has
   finished the current sound buffer (`gc_state_unready`): nothing is waiting,
   the buffer is past its middle, and it stays so for a millisecond. A state
   taken in the middle would leave the game waiting for an answer that came long
   ago: a load into a DSP still at work silenced Mario Kart: Double Dash for
   good. After 1.5 seconds without a perfect moment one in the middle of a
   picture will do, after 3 one with mail the game does not take; after 4 it
   gives up.
2. **The processor.** `gc_state_switch` keeps the registers and moves to a stack
   in MEM2, since the game's own is in the memory being replaced. After a load
   it returns with the state's registers, to the call that saved the state.
3. **The memory.** MEM1 (24 MB) and the ARAM (16 MB, in MEM2 while RiftWii runs
   the game) go through a small word-based packer in 64 KB blocks, and to the
   card in 32 KB writes.
4. **The hardware.** The registers memory does not show: the graphics chip's
   place in its command list, the video, audio, controller and interrupt
   settings. The processor sends drawing commands 32 bytes at a time, and what
   waits for the rest cannot be read, nor how much it is: 32 numbered bytes are
   sent after it to a buffer of RiftWii's, and the last one to arrive tells
   (`gc_state_take_pipe`). WPAR's "not empty" bit is no help: games wait for it
   to clear with bytes left in there (Mario Party 4 at its start). After a load
   a command list of RiftWii's own empties the chip's texture cache and sets the
   last mark it came past (GXReadDrawSync): Star Fox Adventures waits for the
   next one and would stand still for ever. The chip takes the list 32 bytes at
   a time, so it may have the first part of a command only (Custom Robo and
   Super Mario Strikers read their controllers while they draw). `gc_list.h`
   finds how much, reading the list from the last end of a picture on (when that
   does not tell, there is no save), and a load ends its own list with that part.
5. **RiftWii's own part.** Its alarms are links in the game's alarm queue, so
   they travel with it (`gc_state_own_piece`: a new alarm belongs there).
   What belongs to the console now stays: the controllers, the open SD card and
   where the memory card's file is on it.
6. **The time.** The time base goes back too, so the game does not notice the
   break. Its clock shows the time of the state until it is started again.

## Limits

- The graphics chip's settings and the DSP's own memory cannot be read back.
  They are left as the running game had them. That is right for a state of the
  same scene. One loaded somewhere quite different (from the title screen into a
  level, say) relies on the game sending its settings again.
- The sound buffer that was playing, a few milliseconds of it, starts again
  after a save or a load: the hardware cannot be told to go on in its middle.
- A state brings back what the game asked of the Wii Remotes' motors, but the
  adapter's controllers are not stopped for the pause.
- The state's file is made before the loader knows everything about the game.
  When it then has to turn save states off (no memory card functions found, no
  memory left), the file stays on the SD card, unused.
- A read error in the second half of a load, after the file was checked, leaves
  no game to go back to: RiftWii returns to its menu. The game's memory card saves are written before a load
  starts.

## Testing

Test builds only: `sd:/riftwii/gc/test/state` saves at the 1500th pad read and
loads at the 2100th and after every 900 more.
