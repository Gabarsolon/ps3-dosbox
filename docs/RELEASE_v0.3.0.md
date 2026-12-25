## 🕹️ What it is

DOSBox for the PS3 with a recompiler for the console's PowerPC CPU. The older port, DoPsBox (2011), has only the interpreter.

This is the first release that was measured on a real console. It is still a pre-release: sound, controls and most games need testing by people.

## ⚡ New since 0.1.0

- Much faster recompiler. In the 3D game Network Q RAC Rally, a race runs at full speed with about 164000 cycles per ms; 0.1.1 reached about 28000.
- The race at 640x480 gets about 29 to 36 finished game frames per second, depending on the scene. (An earlier version of these notes said 39. That number was too high: it counted half-drawn pictures as new ones.)
- An SPE draws the pictures of 256-colour games.
- New automatic cycle control: it uses the time the console has and no longer drops to a third after a short delay.
- The file list opens any folder on the console or on USB sticks.
- The app no longer hangs when it is closed.

## 📦 Install

1. Needs a PS3 with CFW or HEN. Install `PS3-DOSBox.pkg` with the Package Manager, from the idle XMB. You can install it over an older version.
2. Copy DOS games to the console or a USB stick, one folder per game.
3. Start **PS3 DOSBox** and choose the game's `.exe`, `.com` or `.bat`. For 3D games leave the cycles on **auto** or **max**.

Controls and settings are in the [README](https://github.com/Gabarsolon/ps3-dosbox#controls).

## ✅ Tested

- On a PS3 slim (CECH-25xx, Evilnat 4.93): the program of this package ran the rally game from start to the race and returned to the XMB. The package file itself was only checked on a PC.
- On a PC (qemu): random CPU programs, 16-bit, 32-bit and flat 32-bit, give the same results with the recompiler and the interpreter.

## ❓ Not tested

- Sound, controller, USB keyboard and mouse have not been checked by a person.
- Other games on a console, other console models, HEN.

## 🐞 Reporting

Please send the console model, the firmware, the game and `/dev_hdd0/dosbox/ps3-dosbox.log`. The log starts again at every app start, so copy it right after the problem.

If the app closes or hangs right after starting, start it again: it then skips the recompiler.

## 📄 License

GPL-2.0-or-later. The source of this build is the tag `v0.3.0`.
