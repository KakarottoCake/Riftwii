# RiftPlay: play Wii and GameCube games online with friends

RiftPlay lets friends in different homes play the same Wii or GameCube game
together, on their own consoles. Every console runs its own copy of the game,
and RiftWii only sends what the players press, so it needs very little
internet. It works on the same home network too.

Up to four consoles can play in a room, and others can watch.

## What everyone needs

- A Wii, or a Wii U in Wii mode, connected to the internet.
- The same RiftWii version on every console (Settings > Online >
  Check for updates).
- Their own copy of the same game, with the same region, disc version, mods
  and options. The room checks this and says what differs.

## Playing

1. Open the game's page and pick **RiftPlay**.
2. One player picks **Host a room**. The room shows a code, like `KART-42QX`.
3. The others pick **Join a room**, then **Room code**, and type it. On the
   same home network the room is in the list, with no code needed. **Watch**
   joins without a controller.
4. When everybody is in, the host presses **Start game**.

If someone is in your room who shouldn't be, press - and pick them under
**Remove a player**. They can't join that room again.

Nobody has to open a port on their router for a room code. Each player uses
the first controllers on their own console, and the room shows who is which player.

<table>
  <tr>
    <td width="50%"><img src="screenshots/riftplay-game-page.png" alt="Pick RiftPlay on a game's page"><br><p align="center">Pick RiftPlay on a game's page</p></td>
    <td width="50%"><img src="screenshots/riftplay-start.png" alt="Host, join or watch"><br><p align="center">Host, join or watch</p></td>
  </tr>
  <tr>
    <td width="50%"><img src="screenshots/riftplay-host.png" alt="Your room and its code"><br><p align="center">Your room and its code</p></td>
    <td width="50%"><img src="screenshots/riftplay-type-code.png" alt="A friend types the code"><br><p align="center">A friend types the code</p></td>
  </tr>
  <tr>
    <td width="50%"><img src="screenshots/riftplay-join.png" alt="Rooms at home show up by themselves"><br><p align="center">Rooms at home show up by themselves</p></td>
    <td width="50%"><img src="screenshots/riftplay-room.png" alt="Four players on two Wiis"><br><p align="center">Four players on two Wiis</p></td>
  </tr>
  <tr>
    <td width="50%"><img src="screenshots/riftplay-watch.png" alt="Others can watch"><br><p align="center">Others can watch</p></td>
    <td width="50%"><img src="screenshots/riftplay-ready.png" alt="Everyone sees which controller is theirs"><br><p align="center">Everyone sees which controller is theirs</p></td>
  </tr>
  <tr>
    <td width="50%"><img src="screenshots/riftplay-keep-save.png" alt="Keep or delete the host's save"><br><p align="center">Afterwards, keep the host's save or delete it</p></td>
    <td></td>
  </tr>
</table>

In Wii games RiftPlay shares Wii Remotes, with a Nunchuk or Classic
Controller if one is plugged in. A GameCube or USB controller can take a Wii
Remote's place:

- On the game's page, open **Options** and set **Controllers act as** to the
  kind the game wants, such as **Sideways Wii Remote** for New Super Mario
  Bros. Wii. Only the player with that controller needs it.
- The first controller plays as the first Wii Remote on that console, in any
  port. A real Wii Remote that is on comes first, so leave it off.
- A controller that stays a GameCube controller does nothing in a RiftPlay
  Wii game. GameCube games use GameCube controllers as always.

Everyone plays on the host's save. Your own save isn't touched, and
after the game a guest can keep the host's save or delete it. A Wii room's
host can also pick a fresh start.

The host chooses the **Button delay** (Short, Normal or Long). Short feels
quicker, and Long is smoother when the players live far apart.

## Games that work

These games stayed in step on all consoles in our tests. Most of those tests
ran on emulated consoles. The games marked with a star were also played on
real ones.

| Wii | GameCube |
| --- | --- |
| New Super Mario Bros. Wii ★ | Mario Party 4 |
| Newer Super Mario Bros. Wii ★ | Mario Party 6 ★ |
| Wii Sports ★ | Mario Party 7 |
| Wii Sports Resort ★ | Mario Kart: Double Dash!! |
| Wii Play | Soulcalibur II |
| Wii Play: Motion | |
| Wii Party | |
| Mario Party 8 | |
| Mario Party 9 | |
| Donkey Kong Country Returns | |
| Mario Super Sluggers | |
| Kirby's Epic Yarn | |
| Fortune Street | |
| Dragon Ball Z: Budokai Tenkaichi 3 | |

Every other game is untested, so please try yours. If it works, tell us on
the [Discord](https://discord.gg/gGsTdjjQaK). If it doesn't, send a problem
report from every console in the room (Settings > Help > Send a problem
report). We use those reports to add support for it.

Mario Party 5, Super Mario Strikers, Luigi's Mansion, The Wind Waker and
Resident Evil 4 started fine, but we haven't played them far yet.

These games have trouble or were barely tried: Super Mario Galaxy 2 (the two
screens can drift apart), Excite Truck (only the start was tried), F-Zero GX,
Kirby Air Ride, Mario Power Tennis and Super Monkey Ball 2.

Mario Kart Wii, Super Smash Bros. Brawl and Super Smash Bros. Melee aren't in
RiftPlay, because they have online play of their own. For Mario Kart Wii use
RiftWFC or another server. For Smash use Brawl Online or Melee Unlocked.

## If something goes wrong

- "Not in step" means the consoles no longer show the same game, and RiftWii
  has stopped sharing the controllers. Send a report from every console.
- Going back to the Wii Menu during a RiftPlay game can leave some real
  consoles on a black screen. Hold POWER to turn the Wii off.
- New Super Mario Bros. Wii went out of step once in World 1-4, and
  Mario Party 9 after a while on a board in an older test build. If you
  see either, reports help.
- If a room won't connect by code, the players' routers may not allow a
  direct connection. The host's room then shows **Set up internet play**, with
  the port to forward.
- A phone hotspot can change a console's connection in the middle of a game.
  RiftPlay follows it, but the other player's router may still block the new
  one, and the game then ends after 15 seconds. Forwarding the port on that
  router helps, and so does home internet instead of the hotspot.

For how it works inside, see [NETPLAY.md](NETPLAY.md) (the design rules and
GameCube games) and [WIINETPLAY.md](WIINETPLAY.md) (Wii games).
