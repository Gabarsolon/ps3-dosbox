## 🕹️ What it is

DOSBox for the PS3 with a recompiler for the console's PowerPC CPU. The older port, DoPsBox (2011), has only the interpreter.

**This build has not run on a real console yet.** It is a pre-release for testing.

## 📦 Install

1. Needs a PS3 with CFW or HEN. Install `PS3-DOSBox.pkg` with the Package Manager, from the idle XMB.
2. Copy DOS games to `/dev_hdd0/dosbox/`, one folder per game, or to a folder named `dosbox` on a USB stick.
3. Start **PS3 DOSBox** and choose the game's `.exe`, `.com` or `.bat`.

Controls and settings are in the [README](https://github.com/Gabarsolon/ps3-dosbox#controls).

## ✅ Tested on a PC

- 512 random CPU programs give the same results with the recompiler and the interpreter on emulated PowerPC64 (qemu). 32 of them were also run in the PS3 program under RPCS3, with its code memory made writable for the test, with the same results.
- File list, picture scaling, DOS prompt and writing files work in RPCS3.
- The recompiler was about 4 times faster than the interpreter on qemu and 2.5 times on RPCS3. The PS3 can be different.

## ❓ Not tested

- Generated code on a real console. If the test at start fails, the app uses the interpreter and says so in the file list.
- Sound, controller, USB keyboard and mouse.
- Games, and speed on a console.
- HEN.

## 🐞 Reporting

Please send the console model, the firmware and `/dev_hdd0/dosbox/ps3-dosbox.log`. The log starts again at every app start, so copy it right after the problem. The scores of `BENCH.COM` (in the app's `USRDIR/dos` folder) with cycles **max**, for the cores **dynamic** and **normal**, help too.

If the app closes or hangs right after starting, start it again: it then skips the recompiler.

## 📄 License

GPL-2.0-or-later. The source of this build is the tag `v0.1.0`.
