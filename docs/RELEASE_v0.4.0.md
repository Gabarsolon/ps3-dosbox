## 🕹️ What it is

DOSBox for the PS3 with a recompiler for the console's PowerPC CPU. The older port, DoPsBox (2011), has only the interpreter.

This is still a pre-release: sound, controls and most games need testing by people.

## ⚡ New since 0.3.0

- **Network Q RAC Rally runs at its full frame rate.** A race at 640x480 with the highest graphics settings of the game (full window, high quality, all effects, camera behind the car) shows 50 different pictures per second at full speed. That is the limit of the game itself. 0.3.0 got about 29 to 36, with the small window and low quality that the game starts with. (An earlier version of these notes said 60. That number was wrong: the game draws up to 65 times per second then, but some of these pictures are the same as the one before.)
- The recompiler puts the instructions of a block into an order that suits the PS3's CPU.
- Short loops for textured pixels and for copying memory.
- Faster flags and jumps.
- The automatic cycle control uses a little more of the CPU.
- The app no longer crashes when a DOS program ends before it has shown a picture.

## 📦 Install

1. Needs a PS3 with CFW or HEN. Install `PS3-DOSBox.pkg` with the Package Manager, from the idle XMB. You can install it over an older version.
2. Copy DOS games to the console or a USB stick, one folder per game.
3. Start **PS3 DOSBox** and choose the game's `.exe`, `.com` or `.bat`. For 3D games leave the cycles on **auto** or **max**.

L3+R3 goes back to the file list at once. Games that save their settings when they end need their own exit for that.

Controls and settings are in the [README](https://github.com/Gabarsolon/ps3-dosbox#controls).

## ✅ Tested

- On a PS3 slim (CECH-25xx, Evilnat 4.93): the rally game from start to the race, four parts of a race (about 32 s, slow driving on an open road), and back to the XMB. That was the same source with the old version number; the package file itself was only checked on a PC.
- On a PC (qemu): random CPU programs, 16-bit, 32-bit and flat 32-bit, give the same results with the recompiler and the interpreter. Pictures of the race are the same with and without the new pixel loops.

## ❓ Not tested

- Busier parts of a race and faster driving may drop below 50. The menus of the rally game run at about 94 % speed.
- Sound, controller, USB keyboard and mouse have not been checked systematically.
- Other games on a console, other console models, HEN.

## 🐞 Reporting

Please send the console model, the firmware, the game and `/dev_hdd0/dosbox/ps3-dosbox.log`. The log starts again at every app start, so copy it right after the problem.

If the app closes or hangs right after starting, start it again: it then skips the recompiler.

## 📄 License

GPL-2.0-or-later. The source of this build is the tag `v0.4.0`.
