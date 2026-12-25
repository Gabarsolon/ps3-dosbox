# ps3-dosbox

DOSBox for the PlayStation 3 with a **recompiler** (dynamic core) for the console's PowerPC CPU.

The older PS3 port, DoPsBox (2011), has only the interpreter and gets slow above about 10000 cycles. A recompiler translates DOS code to PowerPC code once and then runs it directly.

**Status: works on a real console.** The recompiler runs on a PS3 slim (CECH-25xx) with Evilnat 4.93, and the games in the table below run on it. Builds are on the [releases page](https://github.com/Gabarsolon/ps3-dosbox/releases).

It needs custom firmware. HEN and other console models have not been tested. If a console refuses to run generated code, the app says so in the file list and uses the interpreter.

## Games on the console

Measured by an automatic test that starts each game and plays a short part of it, with cycles **max**. Different pictures that the game draws per second. The TV shows 60 of them at most.

Game speed was 95 to 100 % in these parts. Loading and menus are slower (87 to 98 %) and can stop for up to 0.7 seconds:

| Game | Pictures per second | Remark |
|---|---:|---|
| Network Q RAC Rally, 640x480, highest settings | 50 | the game's own limit; measured with 0.4.0 |
| Quake, 320x200 | 47 | 18 with 0.4.4 |
| Doom | 35 | the game's own limit |
| Duke Nukem 3D, 320x200 | 100 | about 37 with 0.4.4 at 60000 cycles |
| Duke Nukem 3D, 640x480 | 40 | 17 with 0.4.4 |
| Commander Keen 4 | 35 | the game's own limit |
| Tyrian | 35 | the game's own limit; too slow with 0.4.4 |
| Warcraft II demo, 640x480 | - | full speed; the picture only changes where something moves |
| Day of the Tentacle demo | 7 | full speed; the introduction is drawn at this pace |

Except for the rally game, these numbers were measured with 0.4.5.

## Screenshots

TV pictures from the PS3 with 0.4.5. The number at the top left is the frame rate counter of the app (L3). It counts different pictures, so it is low where little moves.

| | |
|:---:|:---:|
| ![DOSBox file list](docs/screenshots/dosbox_menu.jpg)<br>DOSBox file list | ![Network Q RAC Rally, 640x480, highest settings](docs/screenshots/rally.jpg)<br>Network Q RAC Rally, 640x480, highest settings |
| ![Quake](docs/screenshots/quake.jpg)<br>Quake | ![Duke Nukem 3D, 640x480](docs/screenshots/duke3d_640x480.jpg)<br>Duke Nukem 3D, 640x480 |
| ![Duke Nukem 3D, 320x200](docs/screenshots/duke3d_320x200.jpg)<br>Duke Nukem 3D, 320x200 | ![Doom](docs/screenshots/doom.jpg)<br>Doom |
| ![Commander Keen 4](docs/screenshots/keen4.jpg)<br>Commander Keen 4 | ![Tyrian](docs/screenshots/tyrian.jpg)<br>Tyrian |
| ![Warcraft II demo](docs/screenshots/warcraft2.jpg)<br>Warcraft II demo | ![Day of the Tentacle demo](docs/screenshots/tentacle.jpg)<br>Day of the Tentacle demo |

<!-- progress:start -->
## Progress

![Project progress 92%](docs/progress.svg)

**Overall: about 92%** (effort-weighted estimate; the real risk is not evenly spread).

| Stage | Weight | Done |
|---|---:|---|
| 64-bit PowerPC recompiler, tested against the interpreter | 35% | `██████████` 95.0% |
| PS3 application (video, sound, input, file list) | 25% | `████████░░` 75.0% |
| Package build and checks | 5% | `██████████` 100% |
| Recompiler runs on a real console | 20% | `██████████` 100% |
| Speed work after console measurements | 15% | `██████████` 100% |

_Last update: 2026-12-25. The core also runs in RetroArch (RetroRSX) with the recompiler: built with PSL1GHT and measured on the console_
<!-- progress:end -->

## What is tested

| What | Result | Label |
|---|---|---|
| Recompiler against interpreter, more than 2000 random programs (16-bit, 32-bit protected mode, flat 32-bit programs, programs with paging and page faults, strings, jumps, self-modifying code, FPU) on emulated big-endian PowerPC64 | no differences, except for the sign of a NaN in FPU programs, which the PC sets differently | PROVEN (PC, qemu) |
| A 3D rally game, 4900 frames | same pictures with and without the newest optimisations | PROVEN (PC, qemu) |
| File list, picture scaling, DOS prompt, drawing on an SPE | works | PROVEN (RPCS3) |
| Generated code on a real console | works | PROVEN (CECH-25xx, Evilnat 4.93) |
| Same game on the console, fixed 20000 cycles, version 0.1.1 against a 0.2.0 build without SPE drawing and flag skipping | race 139 % to 249 % speed, menus 100 % to 183 % | PROVEN (console) |
| The same race on the console at fixed 50000 cycles, before and after SPE drawing and flag skipping | 128 % to 165 % speed | PROVEN (console) |
| 0.2.0 with automatic cycles on the console | race 100 % speed at about 74000 cycles, menus 92 to 96 %, returns to the XMB | PROVEN (console) |
| Finished game frames per second while driving, by cycles per ms: 160000 / 340000 | 28.7 / 61.1 | PROVEN (PC), counted in the game's own drawing loop |
| 0.3.0 at fixed 115000 cycles on the console | race about 170 % speed | PROVEN (console) |
| 0.3.0 with automatic cycles on the console, 640x480, game settings unchanged | race 100 % speed at about 164000 cycles, menus 94 % | PROVEN (console) |
| The same: finished game frames per second | about 29 to 36, depending on the scene. The 39 given earlier counted half-drawn pictures | INFERRED from the cycles |
| Before 0.4.0, with the new instruction order: runs of the drawing loop per second in five parts of a race (about 38 s), automatic cycles, 640x480, the settings the game starts with (smallest window, low quality, cockpit) | 62.7 to 67.7 at 100 % speed | PROVEN (console) |
| The same build at the highest settings (full window, high quality, all effects, camera behind the car) | 53.8 to 57.5 at 100 % speed | PROVEN (console) |
| 0.4.0 at the highest settings, with the loops for textured pixels: four parts of a race (about 32 s, slow driving on an open road) | 60.6 to 65.3 at 100 % speed, about 408000 to 416000 cycles | PROVEN (console) |
| Different pictures per second in the same race, counted by the app (L3) | 50.0: the game makes no more than 50, faster runs of its loop draw the same picture again | PROVEN (console) |
| Leaving a game goes back to the file list (since 0.4.3) | works | PROVEN (console) |
| Sound | reaches the TV in the game tests; nobody has judged its quality yet | PROVEN (console) for the signal only |
| USB keyboard and mouse | not checked yet | UNKNOWN |
| The core for RetroArch (RetroRSX 0.1.84) on the console, automatic cycles | 27 random programs in one session equal to the interpreter; Quake 39, Duke Nukem 3D at 640x480 34, Doom 35 pictures per second at 99 to 100 % speed | PROVEN (console) |

## Install

1. Install `PS3-DOSBox.pkg` with the Package Manager, from the idle XMB.
2. Copy DOS games to the console or a USB stick, anywhere you like, one folder per game. `/dev_hdd0/dosbox/` has a shortcut in the file list.
3. Start **DOSBox**, open a folder and choose the game's `.exe`, `.com` or `.bat`. `.conf`, `.iso`, `.cue` and `.img` files work too.

Start opens a DOS prompt with the current folder as drive C. DOS programs can change and delete everything in that folder.

## Controls

File list: Cross opens, Circle goes back, L1/R1 page, Square changes the CPU core, Triangle the cycles, Select the sound card.

| In DOS | Mouse and keys mode | Joystick mode |
|---|---|---|
| Left stick | mouse | joystick |
| D-pad | arrow keys | joystick |
| Cross / Circle | left / right mouse button | buttons 1 / 2 |
| Square / Triangle | Space / Enter | buttons 3 / 4 |
| L1 / R1 / L2 / R2 | Ctrl / Alt / Shift / Y | |
| Start | Esc | Esc |
| Select | on-screen keyboard | on-screen keyboard |

R3 changes the mode, L3 shows the frames per second, pressed again also the speed of the CPU, a third time nothing; L3+R3 together go back to the file list. A USB keyboard and mouse work as well.

## CPU core and cycles

- **dynamic**: always the recompiler. **auto**: recompiler for protected-mode games only. **normal**: interpreter.
- Cycles **auto** runs real-mode games at 3000 cycles and protected-mode games as fast as possible. "As fast as possible" is measured all the time and leaves a small reserve for smooth pictures and sound. Raise the number for slow games, lower it for games that run too fast.

To compare the cores on your console, start `BENCH.COM` (in the app's own `dos` folder) with cycles **max**, once with core dynamic and once with normal.

## If something goes wrong

The log is `/dev_hdd0/dosbox/ps3-dosbox.log`. If the app closes right after starting, start it again: it then skips the recompiler. Delete `/dev_hdd0/dosbox/jit-probe-running` to try the recompiler again.

## Layout

- `core/`: DOSBox (libretro `dosbox-svn`, see [docs/SOURCES.md](docs/SOURCES.md)) with the changes for the PS3
- `core/libretro/Makefile.libretro`: builds the same core for RetroArch on the PS3 ([RetroRSX](https://github.com/HunterBowTen/retroarch-ps3)), see [docs/BUILDING.md](docs/BUILDING.md). There is no release of it yet.
- `core/src/cpu/core_dynrec/risc_ppc64be.h`: the recompiler backend
- `app/`: the PS3 application around the core
- `tests/`: the comparison of recompiler and interpreter
- `tools/`: package build and checks
- `docs/`: how it works, sources, plan
- `deliverables/`: checksums and contents of the last package

Building and testing: [docs/BUILDING.md](docs/BUILDING.md). How the recompiler works: [docs/RECOMPILER.md](docs/RECOMPILER.md).

## License

GPL-2.0-or-later, like DOSBox. This project is not connected with the DOSBox team or Sony.
