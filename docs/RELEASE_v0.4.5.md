## 🕹️ What it is

DOSBox for the PS3 with a recompiler for the console's PowerPC CPU. The older port, DoPsBox (2011), has only the interpreter.

Eight games were tested on a console by scripts. Controls and other games still need testing by people.

## 🚀 Faster

Pictures that the game draws per second on a PS3 slim, cycles **max**, short scripted parts of each game:

| Game | 0.4.4 | 0.4.5 |
| --- | ---: | ---: |
| Quake (shareware), 320x200 | 18 | **47** |
| Duke Nukem 3D (shareware), 640x480 | 17 | **40** |
| Duke Nukem 3D, 320x200 | 37 (at 60000 cycles) | **100** (the TV shows 60) |
| Doom (shareware) | 30 (at 60000 cycles) | **35**, the game's own limit |
| Commander Keen 4 (shareware) | 30 | **35**, the game's own limit |
| Tyrian | too slow | **35**, the game's own limit |
| Warcraft II (demo), Day of the Tentacle (demo) | full speed | full speed |

What changed inside:

- Floating point instructions are translated to the PowerPC's own ones (Quake).
- Programs with their own memory layout or with paging use the fast memory access too (Quake, Tyrian).
- Loops that change numbers in their own code stay translated (Duke Nukem 3D).

## 🐞 Fixed

- A program that changes code of the block that is running could go on with the old code if that block lies across a page end. No game with this fault is known.
- One more case in which a prepared value was overwritten by the instruction order pass. No game with this fault is known.

## 📦 Install

1. Needs a PS3 with CFW or HEN. Install `PS3-DOSBox.pkg` with the Package Manager, from the idle XMB. You can install it over an older version.
2. Copy DOS games to the console or a USB stick, one folder per game.
3. Start **DOSBox** and choose the game's `.exe`, `.com` or `.bat`. For 3D games leave the cycles on **auto** or **max**.

L3+R3 goes back to the file list at once. Games that save their settings when they end need their own exit for that.

Controls and settings are in the [README](https://github.com/Gabarsolon/ps3-dosbox#controls).

## ✅ Tested

This package on a PS3 slim (CECH-25xx, Evilnat 4.93): the eight games above, played by scripts. All ended normally and had sound. On a PC (qemu), several hundred random CPU programs give the same results with the recompiler and the interpreter, and the games draw the same pictures.

## ❓ Known problems and not tested

- Loading and menus run at 87 to 98 % speed and can stop for up to 0.7 seconds.
- Controller, USB keyboard and mouse have not been checked systematically.
- Other games on a console, other console models, HEN.

## 🐞 Reporting

Please send the console model, the firmware, the game and `/dev_hdd0/dosbox/ps3-dosbox.log`. The log starts again at every app start, so copy it right after the problem.

If the app closes or hangs right after starting, start it again: it then skips the recompiler.

## 📄 License

GPL-2.0-or-later. The source of this build is the tag `v0.4.5`.
