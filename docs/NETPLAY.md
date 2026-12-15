# GameCube controller sync (test builds)

Each player uses port one locally. The host becomes player one, the guest
player two. This shares the Broadband Adapter socket, not its Ethernet frames.

## Baseline (first run)

The paired Dolphin capture `.local/final.txt` shows updates 54,055 and
54,057, 900 comparisons each, no mismatch, and 260 counted reads each.
At 54,000 both reported 3094376531. Guest disc jitter was 12 ms. The
last one-second sample was 12 sends / 396 bytes each; the first run's
commit notes about 13–15 packets/s. Delay four, period four left only one
frame for delivery. Test plugin/GC blob/DOL: 412,764 / 87,136 / 2,748,896
bytes. Release: 403,556 / 81,760 / 2,716,576 bytes.

## Frame boundary

Mario Party 4, US revision 1 (`GMPE01`): the main loop calls 8002e910 once
on the path to updating game logic, before consuming the pad tables. The
sampling callback at 80005cb4 calls PADRead from interrupt context. Waiting
there would prevent alarms, including the disc and network worker, from
running. Gate the main thread instead and sample once per admitted update.
Leave the hardware time base running for IOS, audio and alarms.

The disc executable initializes the word at 801d342c to 0000d9ed.
80005a30 advances it by multiplying by 1103515245 and adding 12345. The
only direct store to that small-data offset in the main text is in this
generator. But three other paths mix its result with the low time-base
word (80032624, 800326d0, 800327a4), and 8005fb04 seeds another generator
directly from the clock. Those four calls and the two save timestamps use
a shared clock derived from the host card header plus 1,012,500 ticks per
update. Leave the generators intact. Loaded modules may have other sources.

## Transport

RWBA version 1 reserves 1 for LAN greetings, 2 for Ethernet bundles,
3 for controller data and 4 for setup. After a warm-up echo the guest times eight round trips
before copying the host card. Allow half the minimum plus the full spread,
rounded to the next 60 Hz frame (L). Reject travel above 12 frames. Use
D = min(L + 1, 12), period k = D - L + 1. The first unsent sample must
leave after at most k - 1 more samples. Send changes immediately with one
frame or less to spare. Lost packets and missed deadlines stall the game;
no prediction. Frame numbers start at one. The initial delay is neutral.
Repeat unacknowledged
samples only. Each batch starts from the last acknowledged state, retained
in a 32-slot ring. Idle frames still need positive confirmation: silence might
mean a lost button press.

Delay stays fixed in play. For a future one-frame change the host proposes
a sampling boundary F at least two windows ahead. Every player must confirm
the old delay, new delay and F before a commit; pause at F without the
commit. Through F-1 use the old mapping. For 4 to 5 repeat the last pad at
F+4 and use sample F at F+5. For 5 to 4 discard sample F (sample F-1
already owns F+4). From F+1 use the new mapping. Never rewrite sent input.

## Checks and reports

Before running each 60th update, hold it until both sides have compared
that update and exchanged verdicts. The short 32-bit fingerprint can
collide. The full comparison also checks the three generator words verbatim,
the main loop counter (801d3a54, incremented at 800059dc–800059e4),
separate running 32-bit input and disc digests, the completion count and
an independent 32-bit digest of both streams in order. This gives each
history two lanes, not cryptographic authentication. The 64-byte header
repeats the last checkpoint until replaced. A host stop is verdict 2;
the guest also checks locally so a missing verdict cannot allow progress.
The histories include frame numbers, so swapping two completion times can
be visible even when the count agrees. This is not proof of identical RAM.
No scan of stacks, audio, video, IOS buffers or loader memory. A four-player
host collects one report per seat for that exact frame, ignores duplicates,
and sends the union of differing fields to all seats before releasing or
ending the update. Only the comparison logic supports four so far.

The test switch accepts `loss N` (discard every Nth send), `outage MS F`
(stop network service starting at F), `lag MS` (vary the wait before a
send up to that limit) and `fault TYPE F`. Set one fault or outage per run.
Fault 1 advances the first generator, 2 holds the next eligible guest read
at a live update gate for one extra update, 3 flips
a byte in the third generator. A quarter second at a blocked gate records
the missing player; ten seconds ends the wait. The reserved SD file
`riftwii/netplay/desync.bin` is 4096 bytes, big endian. Read four words
(frame, difference mask, waiting seat, timed-out seat), then local and peer
sets of eight words (three generators, inputs, disc, count, loop counter,
combined history). Mask bits 0–2 identify exact generator differences,
3 inputs, 4 disc, 5 loop counter and 6 combined history. Offset 80 holds
180 pairs of ten-byte pads indexed by frame modulo 180. Offset 3680 holds
32 triples (frame, disc offset, length) indexed by zero-based completion
modulo 32. Offset 4064 holds the text reason. Copy it before relaunch.

## Asynchronous work

| Source | What the game can see and what remains open |
| --- | --- |
| Disc | The host publishes a cumulative fence at each gate. The guest alarm holds a completed game read until permitted. THP movie prefetch follows audio and is excluded; transitions and blocking reads still need stress testing. |
| Audio, DSP, ARAM | Playback positions, interrupts and DMA completion remain local. The runtime models transfer time, not an agreed update. Games that branch on them need more work. |
| Memory card / EXI | Both start from the host image, with the guest writing a temporary copy. The host checks the returned checksum. Card busy time and callbacks are local; saving mid-party needs verification. |
| Clock | The verified six calls use the shared card seed and update number. Other RTC reads, time-base reads and loaded modules are not virtualized. |
| VI and pads | Retrace stays live during waits. The registered sampler is replaced with one call per admitted update; only the delayed pair reaches the pad table. Direct retrace counters remain local. |
| I/O worker and alarms | Interrupts run between checks. Storage and network delays can lengthen a wait; only counted disc callbacks have a host fence. Other callbacks can still affect logic. |

## Milestones

1. Two consoles through a complete session with deliberate differences detected.
2. Four consoles with loss and jitter on one link.
3. Real Wii performance, interrupts, memory use and Wi-Fi.
4. Internet play, regional latency, adaptive delay, timeouts and long sessions.

## Open problems

**Milestone 1 is not complete.** A guest that has not issued the host's
next read cannot satisfy the gate. Letting it advance anyway gave different
completion frames. The strict gate stops instead. The timing of the first
request, not just its completion, needs investigation. A timeout at a
non-checkpoint can leave the two update numbers apart. The wait message
is in the in-memory report, not a screen overlay. Return to the loader
depends on the launch path; a failed return leaves the game stopped.
Real Wii timing, Wi-Fi, SD writes, interrupts and controller adapters need
two consoles. No real Wii measurements were made.

## Second-run evidence

Two Felk Dolphins used separate SD images, bridges 55748/55749 and UDP
53790/53791. The guest added up to 12 ms of disc delay. Local captures
are under `.local/` (ignored, not release assets).

- `second-party.png` shows Mario and Peach chosen on different machines.
  This intermediate build matched 211 checks through 12,660, then stopped
  both at 12,720. The two SD records showed the same 18,304-byte requests
  at 12,691 versus 12,692. The host now freezes completions after publishing
  its fence until admission. A full party and multiple minigames remain unverified.
- `v2-fault-1-180` and `v2-fault-3-180`: both SD files said “out of step at
  frame 180” on the injected frame, masks 1 and 4. The third word was 0 vs
  0x01000000. A synthetic disc digest change was detected in an earlier
  build, but that is **not** a delayed callback. The real late-read switch
  did not find an eligible gate before the opening stalled. The host test
  exercises a 17→18 completion and checks both digest lanes.
- `v2-outage-500-120` and `v2-outage-3000-120`: both resumed update 120;
  both matched 2045609759 at 240 after 0.5 s and 3002122371 at 180 after
  3 s. Later load gates still stalled. With 13 s off, the first matrix
  recorded both at 120 and both SD files named the timed-out peer. These
  outages deliberately start at a checkpoint, not an arbitrary update.
- `strict.txt`: dropping every 17th send with an 8 ms lag setting matched
  through 240, then stalled on the logo. `gate-title.txt` on the later
  build matched 143 checks through 8,580 (218472469), then timed out at
  8,620 vs 8,617 with 99 vs 95 reads. Do not treat that as successful play.
  Four more boots (`advance-1.log` through `advance-4.log`) stopped on the
  Hudson logo. All four matched through 240, then the host reached 45 reads
  while the guest still had 25. The last stopped at 285 vs 282. The current
  build therefore cannot reliably get through the opening, even on loopback.
- One guest probe range was 81,023–202,523 ticks: L=1, D=2, k=2. The 3 s
  recovery sample measured 30 sends / 1,949 bytes host and 29 / 1,885 guest
  in a second. Dolphin reported about 88–89 ticks per ordinary update and
  peaks of 109 for the measured pad/checkpoint section, excluding callbacks,
  network and report I/O. These are not hardware costs.
- Test plugin/GC blob/DOL: 416,324 / 89,760 / 2,750,016 bytes. Release:
  403,556 / 81,760 / 2,716,576 bytes. The test plugin occupies 390,496 of
  393,216 arena bytes. Host suite: 260 passed. Both builds and project
  rules passed; no configured formatter or linter.
