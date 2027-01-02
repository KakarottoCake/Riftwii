# RiftWii documentation

For players, [GUIDE.md](GUIDE.md) covers installing and using
RiftWii, and [TESTING.md](TESTING.md) is the test plan for testers.
The other pages are for people working on it.

## Current

| Page | What it covers |
| --- | --- |
| [TESTING.md](TESTING.md) | The test plan for testers (also linked above) |
| [CONTROLLER_OVERRIDE.md](CONTROLLER_OVERRIDE.md) | The controller override ("Controllers act as"): GameCube controllers standing in for Wii controllers, the buttons, what it does and doesn't, how to report a game |
| [CONTROLLER_OVERRIDE_GAMES.md](CONTROLLER_OVERRIDE_GAMES.md) | How each Wii game does with the controller override |
| [MAP.md](MAP.md) | Every file and folder, and where to start for each feature |
| [ARCHITECTURE.md](ARCHITECTURE.md) | How a launch works, which file owns what, the memory map, the files on the SD card |
| [DEVELOPING.md](DEVELOPING.md) | Building, tests, Dolphin runs, test scripts, releasing, ground rules |
| [RELEASING.md](RELEASING.md) | The release workflow step by step: one-time setup, every release, test builds, its checks and errors, how it works |
| [THEMES.md](THEMES.md) | Making themes, colour keys, picture sizes and music |
| [APPSTORE.md](APPSTORE.md) | The app store's list: app manifests, apps.json and what the Wii accepts |
| [MODS.md](MODS.md) | Riivolution mods from GameBanana: how mods.json is built, its format, and the store's mods mode |
| [HARNESS.md](HARNESS.md) | The isolated Dolphin setup in detail |
| [USB_HARDWARE_TEST.md](USB_HARDWARE_TEST.md) | Checking SD and USB image boot on a Wii with d2x |
| [CTGPR.md](CTGPR.md) | CTGP-R 1.03: how it is started, d2x's IOS reload block, what a console test must show |
| [RIIFS.md](RIIFS.md) | The RiiFS network-pack protocol and how RiftWii uses it |
| [PHONE_TETHER.md](PHONE_TETHER.md) | Research: could an Android phone's USB tethering stand in for the Wii LAN adapter (verdict, sources, test plan, and the opt-in phone test that both builds carry, off by default) |
| [RVZ.md](RVZ.md) | Reading Dolphin's RVZ disc images without unpacking them |
| [SAVESTATES.md](SAVESTATES.md) | Save states in GameCube games: the buttons, what a state fits, how it is saved and loaded, the limits |
| [CHANNEL.md](CHANNEL.md) | The Wii Menu channel: forwarder, installer and banner |
| [KOREAN_FONT.md](KOREAN_FONT.md) | The Korean menu font: source, rebuild and checks |
| [HEADLESS.md](HEADLESS.md) | Starting a game through RiftWii from another loader |
| [MEMORY.md](MEMORY.md) | What takes RiftWii's MEM1, the limits, and the start-up stash that moves the font and translations to MEM2 |
| [PLUGINS.md](PLUGINS.md) | Plugins: optional code bundled with RiftWii, loaded from the card into MEM2 on first use to relieve MEM1 (stage (a), the loader and a test plugin, built; the rest a design) |
| [ATTRIBUTION_AUDIT.md](ATTRIBUTION_AUDIT.md) | Checking NOTICE.md against the code (how to run the audit) |
| [BLUETOOTH.md](BLUETOOTH.md) | Research: other Bluetooth controllers without a cIOS, and what exists toward it |

## History

Written while RiftWii was being built, kept because code comments cite
their sections. They describe the project as it was on their dates.
Where they disagree with the code, the code is right. "Conductor" and
"Muse" are the AI assistants that reviewed and wrote code under the
maintainer's direction (see "About AI assistance" in the main README).
"USB Loader GX Riiloaded" in them is an earlier, abandoned, unpublished
attempt to add Riivolution support to a fork of USB Loader GX. These
documents are the rules that kept its code out of RiftWii. Credit for
the parts of USB Loader GX that RiftWii does follow is in
[NOTICE.md](../NOTICE.md), checked against the code by
[ATTRIBUTION_AUDIT.md](ATTRIBUTION_AUDIT.md) (`tools/attribution_audit.py`).

| Page | What it was |
| --- | --- |
| [CONDUCTOR_REVIEW.md](CONDUCTOR_REVIEW.md) | The first review, 2026-09-18 |
| [CONDUCTOR_REVIEW_2.md](CONDUCTOR_REVIEW_2.md) | The runtime design and the gates it passed, with the Dolphin findings (section 23: why the runtime's code lives in MEM1) |
| [MUSE_HANDOFF_1.md](MUSE_HANDOFF_1.md) | Early implementation tasks |
| [HANDOFF_2026-09-20.md](HANDOFF_2026-09-20.md) | Savegame review fixes before the first hardware run |
| [CHANGES_2610.md](CHANGES_2610.md) | Dated release notes for the 2610 line (history, kept as written) |
