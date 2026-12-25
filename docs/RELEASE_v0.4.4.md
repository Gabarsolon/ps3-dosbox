## 🕹️ What it is

DOSBox for the PS3 with a recompiler for the console's PowerPC CPU. The older port, DoPsBox (2011), has only the interpreter.

This is still a pre-release: controls and most games need testing by people.

## 🐞 Fixed since 0.4.0

- **Doom drew wrong wall and floor textures.** The recompiler lost a value after each write to the video memory. Other games that draw straight to the screen may have had the same fault.
- **Duke Nukem 3D quit by itself** while loading.
- Leaving a game now returns to the file list. In 0.4.0 it ended in the XMB.

## ✨ New

- The app is called **DOSBox** on the XMB and has the DOSBox icon.
- L3 shows the frames per second.
- `ps3-dosbox-before.log` keeps the log of the run before.

## 📦 Install

1. Needs a PS3 with CFW or HEN. Install `PS3-DOSBox.pkg` with the Package Manager, from the idle XMB. You can install it over an older version.
2. Copy DOS games to the console or a USB stick, one folder per game.
3. Start **DOSBox** and choose the game's `.exe`, `.com` or `.bat`. For 3D games leave the cycles on **auto** or **max**.

L3+R3 goes back to the file list at once. Games that save their settings when they end need their own exit for that.

Controls and settings are in the [README](https://github.com/Gabarsolon/ps3-dosbox#controls).

## ✅ Tested

This package on a PS3 slim (CECH-25xx, Evilnat 4.93), played by scripts for about 20 to 50 emulated seconds each. All ended normally and had sound:

| Game | Result |
| --- | --- |
| Doom (shareware) | about 30 frames per second at 60000 cycles, with time to spare |
| Duke Nukem 3D (shareware), 320x200 | about 37 at 60000 cycles, with time to spare |
| Duke Nukem 3D, 640x480 | about 17, full speed with `max` cycles |
| Quake (shareware) | about 18, full speed with `max` cycles |
| Commander Keen 4 (shareware) | about 30, with time to spare |
| Warcraft II (demo), Day of the Tentacle (demo) | full speed |

On a PC (qemu): random CPU programs, now also ones that draw to the video memory, give the same results with the recompiler and the interpreter.

## ❓ Known problems and not tested

- **Tyrian is too slow**: the menu and the demo run at about 65 % speed at 30000 cycles.
- Quake is slower than on a fast Pentium.
- Controller, USB keyboard and mouse have not been checked systematically.
- Other games on a console, other console models, HEN.

## 🐞 Reporting

Please send the console model, the firmware, the game and `/dev_hdd0/dosbox/ps3-dosbox.log`. The log starts again at every app start, so copy it right after the problem.

If the app closes or hangs right after starting, start it again: it then skips the recompiler.

## 📄 License

GPL-2.0-or-later. The source of this build is the tag `v0.4.4`.
