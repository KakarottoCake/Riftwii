# RiftWii without an installed cIOS

IOS is the Wii's system software. Games on an SD card or a USB drive need a
changed one, and today that is d2x, a "cIOS" players install themselves. The
idea in [issue 718](https://github.com/KakarottoCake/Riftwii/issues/718) is
that RiftWii uses the console's own IOS instead and adds what it needs in
memory, for that one launch. Nothing would be installed or written to the
Wii's memory.

**This is not in RiftWii yet.** What exists is the first step: knowing which
IOS versions could be used. Every launch still works as before.

## What exists

| Part | What it does |
| --- | --- |
| `include/riftwii/iosimage.hpp`, `src/patching/iosimage.cpp` | Reads the file an IOS starts from, lists its pieces and recognizes its kernel, the innermost part of IOS |
| `wii/launch/iosimages.cpp` | Runs that over every installed IOS and logs the result. It only reads. |
| `tests/iosimage_tests.cpp` | Made-up files, whole and damaged. Nintendo's are not in the repository. |

It is only in the test build: put `iosimages` in `sd:/riftwii/autorun.txt`
and read `sd:/riftwii/autorun.log`:

```
IOS images: IOS58 is known (a Wii's kernel of IOS56 to 80, 2d0239d0, 15 pieces, 168920 bytes)
IOS images: IOS28 is left alone: it lets games use MEM2 up to 0x937e0000 (...)
IOS images: 24 of 47 installed IOS versions are ones RiftWii knows
```

The eight letters and digits are the start of the file's SHA-1, so two logs
show whether two consoles hold the same kernel.

"Known" means that RiftWii knows where that kernel would have to be changed.
It doesn't mean that changing it was tried.

## What was found

[Pro2vWii](https://github.com/siahisaforker/Pro2vWii) adds a controller driver
to the Wii U's Wii mode this way and keeps it there when a game loads its own
IOS. Its developer lets RiftWii use the code. Two places in the kernel matter:
the call after a module is loaded, and the last one before the next IOS starts.

- **A Wii's kernels are not a Wii U's.** None of the IOS versions of an
  original Wii matched Pro2vWii's list. The same two places are there, but the
  routines they name sit 32 bytes earlier.
- **IOS36 is a kernel of its own on a Wii.** On a Wii U it is the same as
  IOS31 to 35.
- **IOS28 leaves games more memory**, the part Pro2vWii's driver lives in. It
  is left alone on both consoles.
- **IOS9 to 22 are built differently** (one file of 50 or 51 pieces). Neither
  Pro2vWii nor RiftWii knows them yet.
- **The versions Nintendo emptied** (such as IOS4 or IOS60) have a known
  kernel, but not the pieces a game needs.

| Kernel | Wii | Wii U |
| --- | --- | --- |
| IOS28 to 35, 38 | known | known |
| IOS36 | known, its own | known, as IOS35 |
| IOS37, 41 to 55 | known | known |
| IOS56 to 62, 80 | known | known |
| IOS9 to 22 | not known | not known |

Checked with one Wii's system files (in the Gecko emulator) and one Wii U's.
Other consoles may hold other versions.

## What is missing

1. Starting a changed copy of the console's own IOS. An unchanged copy that
   starts a game comes first.
2. Serving a game from the SD card to it. d2x does this today, and Pro2vWii
   has nothing for it, because it is about controllers.
3. The same for USB drives.
4. Keeping all that when the game loads its own IOS.
5. Tests on an original Wii and on a Wii U. Dolphin imitates IOS instead of
   running it, so it can't test this. Gecko runs the real one.

d2x stays the way games start, also for every IOS that isn't known.
