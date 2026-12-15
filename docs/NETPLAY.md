# GameCube controller sync (test builds)

Each player uses port one locally. The host becomes player one, the guest
player two. This shares the Broadband Adapter socket, not its Ethernet frames.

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
update. Leave the generators intact. Every 60 updates compare the three
generator words and read count. Loaded modules may have other sources.

## Transport

RWBA version 1, kind 2. Frame numbers start at one. The initial delay is
neutral. Send every four updates at delay four (15 packets/second at 60 Hz);
shorter delays use smaller batches and more packets. Longer delays leave
more time for recovery but make the controls feel later. Repeat unacknowledged
samples only. Each batch starts from the last acknowledged state, retained
in a 32-slot ring. Idle frames still need positive confirmation: silence might
mean a lost button press.

## Open problems

Real Wii timing, Wi-Fi and controller adapters need two consoles.
