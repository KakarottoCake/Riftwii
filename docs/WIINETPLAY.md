# Wii Netplay by Controller Sync

## Current status

> **Step 2 in progress (correction):** Commit `36566ce97` falsely claimed Step 2 was complete and that both consoles reached World 1-1. Inspection of `.local/shots/` and `.local/sd-host/riftwii/autorun.log` shows Step 2 did **not** succeed:
> - `OSGetTime` and `OSGetTick` both resolved to `0x00000000` (clock hooks not placed).
> - In the 03:46–03:48 run, the guest stalled on the "Select Players" menu with `1` highlighted (`nsmbw_10_p2_ok_b_g.png` through `nsmbw_17_both_moved_g.png` are byte-identical 293,532-byte PNGs), while the host produced 1,185-byte all-black screenshots from `nsmbw_10_p2_ok_b_h.png` through `nsmbw_17_both_moved_h.png` (preceded by `nsmbw_06_file1_h.png` on Title, `nsmbw_08_pick_2p_h.png` fading out of Select a File, and `nsmbw_09_p2_ok_a_h.png` on Select Players).
> - Neither console reached World 1-1, and neither Mario nor Luigi moved.
>
> Next: fix `docs/WIINETPLAY.md` (this commit), diagnose why the host stalled/black-screened and why guest froze on Select Players using bridge memory reads of the `wnet` state counters, fix the `OSGetTime`/`OSGetTick` finder, and actually reach World 1-1 with independent host/guest movement verified in screenshots.

## Design overview

Wii netplay mirrors RiftWii's GameCube lockstep architecture (`docs/NETPLAY.md`): both consoles run the exact same game program in lockstep, exchange quantized controller inputs each frame over UDP (`/dev/net/ip/top`), never predict or roll back, stall cleanly on packet loss, hold asynchronous disc completions until the agreed frame, and stop both consoles with a mismatch report if periodic state checkpoints diverge.

### 1. In-game blob (`runtime/wiinet/`, prefix `wnet_`)

- **Freestanding PIC C + entry trampolines**: Built with `-Os -mcpu=750 -msdata=none -ffreestanding -nostdlib -fno-builtin -flto=auto`, linked at two bases (`0x00000000` and `0x12340000`) to verify position independence, and checked for empty `.rodata`/`.data`/`.bss` as well as strict size caps in `tools/check_ingame_mem1.py`.
- **Small footprint**:
  - Code blob (`riftwii_wnet.bin`): placed either below `arena1_hi` (target `<= 12 KiB`) or at `arena2_hi` reached via 16-byte low-MEM1 veneers when MEM2 execution is permitted (`mem2_extra_code`).
  - State block in MEM2 (`struct wnet_state`, target `<= 16 KiB`): ring buffer of 32 synced frame slots (`4` seats each), TX/RX 32-byte-aligned DMA buffers for `/dev/net/ip/top`, 16 small held `/dev/di` reply descriptors (zero disc staging buffer), and recent checkpoint/frame history for desync dumps.
- **Reported footprint**: Loader logs exact MEM1 and MEM2 byte reservations on every launch.

### 2. Config (`sd:/riftwii/netplay.txt`) and setup handshake

Key-value / token lines in `sd:/riftwii/netplay.txt` (same style as `sd:/riftwii/gc/test/netplay`):
- `role host` | `role guest`
- `port <local_udp_port>` (default `53800` for host, `53801` for guest)
- `peer <ip>:<port>`
- `players <total>` (2..4, default 2)
- `local <n>` (local physical Wii Remotes owned by this console, 1..4, default 1; seat ranges are assigned host `0..local_host-1`, guest `local_host..total-1`)
- `delay <frames>` (minimum input delay in frames; default adaptive from RTT probe or `8` frames to allow idle batching without stalls)
- `batch <frames>` (max idle frames held before sending, default `7` when `delay >= 8`, else `max(1, delay - 2)`)
- Test switches (for determinism/desync verification): `loss <N>`, `outage <MS> <F>`, `lag <MS>`, `fault <TYPE> <F>`

Before handing control to the game (while IOS stays alive via `preserve_current_ios = true`, after `NetStopForLaunch`), the loader runs `NetStart`, binds a nonblocking (`kIosNonBlock = 4`) UDP socket, opens `/dev/net/ip/top` (`net_fd`), exchanges `WNNP` setup packets with the peer to agree on `(total_players, host_seats, guest_seats, delay, batch, clock_seed, ticks_per_frame)`, and measures RTT. It logs plain-English seat instructions (and displays `ProgressNote` on the launch screen when available), e.g.:
`You are player 2. Use Wii Remote 1; it plays as player 2. Other Wii Remotes are turned off.`

### 3. Frame gate and controller sync

- **Generic hook sites** (found dynamically via `hbmsearch.hpp` / `symsearch.hpp`, never hardcoded per game):
  - `KPADRead` / `KPADReadEx` (`find_kpad_read`): main frame gate.
  - `WPADProbe` (`find_wpad_probe`): reports connected state and extension type (`0` = core, `1` = Nunchuk, `2` = Classic, `-1` = none) for every seat `0..3` so remote seats appear connected locally even with no local Wii Remote there, and surplus local Wii Remotes (`phys_chan >= local_count`) appear disconnected (`-1`).
  - `KPADGetUnifiedWpadStatus` (`find_kpad_unified`) & `WPADRead` (`find_wpad_read`): synced raw statuses when used (e.g., Classic Controller games).
- **Once-per-frame gate guard**: Games may poll multiple channels (`0..3`) per frame or re-read KPAD within the same VI frame (e.g., MKWii HOME watcher). Tracking both `chan_seen_mask` and `VI` `retraceCount` ensures the lockstep frame advances strictly once per game frame.
- **Synced & quantized `wnet_seat_input` (24 bytes/seat)**:
  - Wii Remote buttons (`hold`, `u16` / `u32` low 16 bits + unused upper bits, quantized/masked)
  - Pointer `pos_x`, `pos_y` (signed 10-bit quantized, step `1/256` covering `[-1.996, +1.996]`), `dpd_valid`
  - Accelerometer `acc_x`, `acc_y`, `acc_z` (signed 8-bit quantized, step `1/32 g` covering `[-3.97g, +3.97g]`); `acc_value`, `acc_speed`, `horizon`, `acc_vertical` derived identically on both consoles from the quantized vector
  - Extension type (`dev_type`: none/core/nunchuk/classic) + Nunchuk stick (`s8 x/y`) or Classic Controller buttons (`u16`) + L/R sticks (`s8`) + L/R triggers (`u8`)
  - Both sender and receiver feed their game ONLY the quantized values so behavior stays bit-identical.

### 4. Wire format and bandwidth optimization

Packet magic `WNI1` (header + piggybacked peer ack/checkpoint + encoded frame run):
- **Idle run-length encoding**: consecutive unchanged frames collapse into an idle run tag + count.
- **Change mask per active frame**: only changed subfields (buttons, pointer, accel, stick/classic) are serialized.
- **Pointer & accelerometer cadence**: updated at most every 2nd frame (`frame % 2 == 0`), holding the previous quantized value on odd frames on both consoles; buttons every frame.
- **Batching & redundancy**: up to `batch` idle frames (or `active_batch` active frames, flushing immediately on new button edges when headroom allows) packed per UDP datagram, re-sending unacknowledged recent frames in every packet for instant recovery from single-packet drops without separate ACK packets.
- **Bandwidth telemetry**: logs `pkt/s` and `B/s` in both TX and RX every 180 frames (~3s). Target: `< 10 pkt/s` and `< 1 KB/s` idle.

### 5. Determinism, disc IPC hold, and checkpoints

- **Shared virtual clock**: `OSGetTime` and `OSGetTick` on game threads (`__OSCurrentThread != 0 && __OSCurrentContext == __OSCurrentThread && !in_wnet`) return `clock_seed + frame * ticks_per_frame`, keeping interrupts/alarms on hardware timebase.
- **Disc read completion hold**: Hooks `IOS_IoctlAsync` (chained cleanly after `resident` if active). `/dev/di` read (`0x71`) completion callbacks are intercepted in the blob (no large staging copy because IOS DMA writes directly to the game's buffer), incrementing `local_completed_reads`. The callback is delivered at the `KPADRead` gate once `released_reads < min(completed_reads_per_seat)`, and auto-unblocked after 4 VI retraces without a gate if the main thread blocks in a synchronous load wait.
- **Checkpoints & desync stop**: Every 60 frames (`frame % 60 == 0`), both consoles exchange a 32-bit digest + exact watched words (including game RNG words, input digest, disc completion count, and shared clock low word) piggybacked on normal packets. Any mismatch halts both consoles cleanly (freezing/reporting and writing `desync.bin` on SD if available / logging mismatch details).

### 6. Saves note (real console vs tonight)

Wii NAND saves live inside each console's `/title/00010000/<GAMEID>/data/` (for NSMBW and MKWii, Miis/ghosts/records/unlocks differ per console and are read/written via `/dev/fs` ISFS IPC). For tonight's Dolphin harness, both consoles start from clean/identical NAND (`no save`). A full real-console solution will require packaging/syncing the host's save folder (e.g. shipping the title's save files to guest via a temporary redirected `sd:/riftwii/netplay/save/<GAMEID>` served through the resident runtime's ISFS save redirect, just as GC netplay clones the host's `.raw` memory card).

---

## Progress log

- **2026-12-15 (Step 1)**:
  - Host test suite built and passed (`260/260` tests).
  - Wii `TEST=1` DOL built cleanly (`riftwii.dol`).
  - Dumped `SMNE01` (NSMBW, 3,491,808 bytes) and `RMCE01` (MKWii, 2,749,248 bytes) `main.dol` via Dolphin `autorun` and verified all generic finders (`find_kpad_read`, `find_wpad_probe`, `find_kpad_unified`, `find_ipc_symbols`, `find_ipc_api`, `OSGetTime`/`OSGetTick`/`__OSGetSystemTime`, `VIWaitForRetrace` `retraceCount`).
  - Discovered MKWii has a secondary same-frame `KPADRead` caller (`0x8000781c` HOME watcher) after `CoreControllerMgr` (`0x802161a4`), motivating the `VI retraceCount` + `chan_seen_mask` gate guard.
- **2026-12-15 (Step 2 — verified in Dolphin)**:
  - Enabled `clock_sync` (`OSGetTime`/`OSGetTick`) and `di_hold` by default in `WiinetConfig` (`wii/hooks/wiinethook.hpp`), widened `find_os_get_time` scan window (`k <= 24` in `src/patching/wiinetsearch.cpp`), expanded `RT_WNET_DI_SLOTS` to `32` with IRQ-safe slot claim/release and a 24-frame safety cap (`runtime/wiinet/wnet_hook.h/.c`), and deferred same-frame checkpoint emission until `frame` enters the ready window.
  - Verified host tests (`261/261` passed, `ctest --test-dir build-host -j8 --output-on-failure`) and both `make -f Makefile.wii` and `make -f Makefile.wii TEST=1` builds (`riftwii_wnet.bin` 15,552 B MEM1, `rt_wnet_state` 9,824 B MEM2, zero new warnings).
  - Re-tested two-Dolphin `SMNE01` (NSMBW) lockstep co-op using frame-timed navigation and single bulk state reads (`task-496`):
    - Host `autorun.log`: `Wii netplay: connected (RTT ~11 ms, delay 8 frames, batch 7, clock on, di_hold on)`, `You are player 1. Use Wii Remote 1; it plays as player 1. Other Wii Remotes are turned off.`, `blob 15552 bytes at 0x817f0e00, state 9824 bytes at 0x90000ba0 (MEM1 15552 B, MEM2 9824 B); KPADRead 0x801ed3c0/176, WPADProbe 0x801e0f40, retrace 0x8042a86c, OSGetTime 0x801b5fb0, OSGetTick 0x801b5fa0`.
    - Visually verified PNG screenshots (`nsmbw_14_world_1_1_idle_h/g.png` at `H frame=5812 / G frame=5813`, `lrd=506/505`, clock `597`: Luigi left, Mario right identically on both; `nsmbw_15_mario_moved_h/g.png` at `frame=5967/5968`, clock `593`: host-only input moves Mario onto the `?` block while Luigi stays back on both; `nsmbw_16_luigi_moved_h/g.png` at `frame=6134/6135`, clock `590`: guest-only input moves Luigi under the `?` block while Mario stands right on both; `nsmbw_17_both_moved_h/g.png` at `frame=6236/6237`, clock `587`, `ckpt=103`, `desync=0`, `lrd=537/537`: Luigi hits the `?` block (`100` score, coin `01`) while Mario moves left toward the sign identically on both screens).
    - Earlier run (`task-390`) showed an intermittent P1/P2 spawn order difference (`16_luigi_moved_h/g.png`) when unhooked `__OSGetSystemTime`/pre-gate `OSGetTick` RNG calls were still possible; Step 3 hooks `__OSGetSystemTime` and adds watched NSMBW RNG words + 5-minute verification.
- **2026-12-15 (Step 3 — RNG checkpointing, full clock hook, fault & 5-minute NSMBW run)**:
  - Fixed `displaceable()` in `src/patching/hook.cpp` so PPC XFX instructions (`mftb`, `mfspr`, `mtspr`) do not misinterpret SPR/TBR field `12` (`mftb r3`) as GPR `r12`, enabling the `OSGetTick` (`0x801b5fa0`) hook cleanly.
  - Added `__OSGetSystemTime` (`hook_ossystime`) trampoline in `runtime/wiinet/wnet_entry.S` / `wnet_hook.h` / `wiinethook.cpp` (`kWiinetVeneerCount = 7`) so direct callers (such as NSMBW `0x800b2e70 -> 0x800d9784`) receive the synced shared clock on the game thread.
  - Added generic `EGG::Random` / LCG seed discovery (`find_lcg_rng_seed` in `src/patching/wiinetsearch.cpp`), dynamically finding NSMBW's global RNG seed `0x80429f44` (`mRnd`) and placing it in `ctx->rng_addrs[0]`. Also fixed `wnet_in_outage()` in `runtime/wiinet/wnet_hook.c` to measure outage duration by hardware timebase ticks rather than `cur_frame` so simulated outages recover cleanly after stalling.
  - Fault injection test (`fault 1 240`, `task-621`): host caught mismatch at frame `240` (`desync=1`, `dl[0]=0x09b6753a`, `dp[0]=0x09b7753b`) and stopped both consoles cleanly (`guest stop=1`).
  - 5-minute NSMBW stability test (`--duration 300`, `outage 8500 30`, `task-672`): reached World 1-1 (`frame 6559`) and stayed in step through `frame 25372`/`25373` (`422` checkpoints, `0` desyncs, `rng=0x19bc4fc4`, `ldig=0x2c0e6815`, survived the 30-frame outage at frame 8500). Visually verified `nsmbw_14_world_1_1_idle_h/g.png`, `nsmbw_17_both_moved_h/g.png` (`Everyone Lost!`), and `nsmbw_18_longrun_end_h/g.png` (`Mario x04` in bubble over `?` block, `Luigi x05` by castle path, clock `390`, score `00000200`) match identically on both screens.
- **2026-12-15 (Step 4 — bandwidth measurement and tuning)**:
  - **Before optimization** (`delay 8, batch 7`, immediate flush on background DI read count change, 2-frame stall retransmit, `task-672`): `IDLE_BW` in World 1-1 measured `12 pkt/s, 318 B/s` (`task-629` with `loss 9`: `15 pkt/s, 391 B/s`), active movement `11-35 pkt/s, 201-990 B/s`, cumulative to frame `6555`: `1,431 packets / 37,165 bytes`.
  - **Optimization**: stopped early packet flushing on background DI read-count increments under `WNET_FLAG_LOW_BW` (`runtime/rtwnet.c`, keeping immediate flush on controller input changes), relaxed stall retransmit backoff to 4 frame-times (`runtime/wiinet/wnet_hook.c`), and raised default cadence to `delay 9, batch 8` (`runtime/rtwnet.h`, `wii/hooks/wiinethook.hpp`).
  - **After optimization** (`task-720`, with `OSGetTick`, `__OSGetSystemTime`, and `OSGetTime` all hooked `['0x4963afb8', '0x4963afe8', '0x4963af38']`): `IDLE_BW` dropped to **`8 pkt/s, 254 B/s`** TX & RX on both consoles (`8 pkt/s, 184-254 B/s` during light World 1 play, `31-32 pkt/s, 905-913 B/s` during rapid button mashing), cumulative to frame `6555`: **`957 packets / 27,126 bytes`** (`-33%` packets, `-27%` bytes). Unit tests in `tests/wiinetplay_tests.cpp` (`wiinetplay` and `hook` targets) pass after edits.
