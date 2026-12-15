# Netplay design rules

RiftWii's netplay runs the same game on every Wii and sends only what the
players press. Each console must then make exactly the same choices from
the same inputs, frame after frame. These rules say how to keep it that
way. They apply to GameCube netplay ([NETPLAY.md](NETPLAY.md)) and Wii
netplay ([WIINETPLAY.md](WIINETPLAY.md)) alike.

They come from two places: playing recorded inputs back on a real console
(the way tool-assisted speedruns are verified), and how emulators such as
Dolphin do netplay. They are ideas only. RiftWii writes its own code and
copies no replay tool's or emulator's source.

## From replaying recorded inputs on a real console

1. **Advance on the game's own reads, never on a timer.** A replay device
   moves to the next input when the game reads the controller, not on a
   clock. That is why it survives slowdowns and skipped frames. Our gates
   are at the game's controller read or video wait. An "update" is one
   time the game asked, not one sixtieth of a second.

2. **Every source of real time has to be shared.** A replay fixes the
   clock and the start-up state, not only the buttons. Anything a game can
   observe that comes from real time must either be the same on every
   console or be agreed like an input. Done so far: the game clock, when
   disc reads finish (released at agreed updates) and the TV field
   (`VIGetNextField` answers from the update count). Still open: when the
   sound interrupt or another thread adds a request to the disc queue.
   Before calling a game fixed, ask what else it reads from the hardware's
   timing: the retrace count, the beam position, the time base, the sound
   position, ARAM transfers, Wii Remote report timing.

3. **Fixed timing beats fast timing.** Replays make a disc load take a set
   time instead of a real one. When a hardware event's timing can't be
   shared, make it a fixed function of the update count, or agree on it
   over the network, even if that is a little slower.

4. **Record where it goes wrong, not only that it did.** Replay tools log
   how many times the game polls the controller each frame, which points
   at the exact frame a replay went wrong. Our read records do this for
   disc reads. When a new split appears, add a record for the event you
   suspect (controller polls, sound interrupts, retrace waits per update)
   rather than guessing.

5. **One console is predictable; two are not.** On one console the
   processor, video and sound share one clock, so a replay only fights the
   disc. Two consoles have two clocks that drift, so their sound and video
   interrupts fall at different points between updates. Never assume a
   hardware interrupt lands in the same update on both consoles.

6. **Compare at the same point.** A screenshot is the last frame drawn and
   can be a frame or two apart between consoles. Judge "the same" only by
   holding both consoles at one update (`test_hold`, test builds only) and
   comparing pictures and memory, and say which memory differs: frame
   buffers, display lists, stacks, timers, sound, or game objects.

## From Dolphin's and other emulators' netplay

7. **Check that everything matches before starting.** RiftWii checks the
   game and the build. It must also check the mod pack: a Riivolution pack
   that differs by one file splits the session. Each console sends a short
   fingerprint of what it is about to apply, and the host refuses to start
   on a difference and tells the players in plain words.

8. **Share the starting point.** Same save (the host's), same clock, same
   settings on every console before the first update. Anything that seeds
   the game at start-up comes from the host.

9. **Only the host changes the delay, at an agreed update.** A later
   option: the host plays with no added delay and the guests carry it, for
   one-against-many play or uneven connections.

10. **No rollback.** An emulator can rewind to a snapshot and replay; a
    real console can't. Our answer to lag is a small fixed delay and
    pausing cleanly, never guessing inputs.

11. **What makes emulator netplay easy is what we lack.** In Dolphin the
    disc, sound, video and processor run on one emulated clock, so only
    inputs need sharing. On real consoles each runs on real time; rules 2
    to 5 are how we make up for it.
