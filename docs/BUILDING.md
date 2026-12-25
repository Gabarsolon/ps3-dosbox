# Building and testing

## Package (Windows)

Needs PS3DK v0.26.0, CMake, Ninja, and Python with `pycryptodome`.

```
python tools/build_ps3_app.py --sdk D:\Tools\ps3dk\ps3-sdk-v0.26.0-windows-x86_64
```

The result is `deliverables/PS3-DOSBox.pkg`. The script checks that the code cache is in the text segment and within reach of the program code, unpacks the package again and compares the files.

`BENCH.COM` is packed if it was built before: `nasm -f bin -o build/dos/BENCH.COM tests/dos/bench.asm`.

## Recompiler tests (Linux or WSL, Debian 13)

Packages: `g++ g++-powerpc64-linux-gnu qemu-user nasm ninja-build rsync python3`.

```
bash tests/ppc64-linux/build.sh ppc64
bash tests/ppc64-linux/build.sh host
bash tests/ppc64-linux/run_cpu_tests.sh 1 40
```

The last command writes 560 random DOS programs (seeds 1 to 40; 16-bit, 32-bit and flat 32-bit), runs each one with the interpreter and the recompiler on emulated big-endian PowerPC64 and with the interpreter on the PC, and compares registers, flags and memory. `tests/ppc64-linux/show_diff.py` prints the first blocks that differ.

Differences between `normal` and `host` in FPU programs can be the sign of a NaN, which the two CPUs choose differently.

The recompiler tests run the backend with 64-bit pointers, on an emulator without an instruction cache.

Whole games: `build/ppc64/runner script file.txt dynamic outdir` plays a script (`app/source/script.h`) with a fixed clock, so two runs give the same pictures, and prints a hash of the picture every 100 frames. Compare the cores or two versions with it. With `NOSCHED=1` the recompiler leaves the order of the instructions alone; all hashes have to stay the same. `SCHEDFROM` and `SCHEDTO` limit the pass to some blocks (counted from 1), which finds the block that breaks a game.

`tests/games` has such scripts for free versions of seven games. The games are not in the repository; `folder` and `program` say what is expected where.

## Measuring on a console

`python tools/ps3_bench.py --host <console> [--eboot EBOOT.BIN] script.txt` needs webMAN MOD and the installed app, with the console idle at the XMB. It starts the app with the script and prints speed, slowest frame and the share of CPU, drawing and sound at each `mark`.

`python tools/test_games.py --host <console>` plays all scripts of `tests/games` on the console, one after the other and without help. The games have to be in `/dev_hdd0/ROMS/<folder>`, and a capture card has to show the console: the tool saves a sheet of pictures per game, measures the sound level, and stops if the TV shows anything but the XMB of the beginning before a start. `--cycles max` lets the app choose the speed, like it does in normal use; the scripts have fixed cycles, so a slow result there can also mean that the script asks for too much.


## Application in RPCS3

A test build runs one program without the file list:

```
cmake -S app -B build/app -G Ninja -DCMAKE_TOOLCHAIN_FILE=<sdk>/cmake/ps3-ppu-toolchain.cmake -DAUTOTEST=ON
cmake --build build/app
python tools/rpcs3_test_self.py build/app/out/ps3-dosbox.elf EBOOT.BIN
```

Copy `EBOOT.BIN` to `dev_hdd0/game/PS3DOSBOX/USRDIR/` of RPCS3. Settings that matter:

- PPU decoder **Interpreter (static)**. The LLVM decoder cannot run code that is written while the program runs.
- **Force CPU Blit** for a correct `screen.ppm`.

The build reads `/dev_hdd0/dosbox/autotest.txt`: core (0 dynamic, 1 auto, 2 normal), cycles (3 is 3000, 7 is 20000), seconds, then the program, or `list` for the file list. It saves the DOS picture as `autotest.ppm` and the TV picture as `screen.ppm`, then ends.

RPCS3 keeps the first decoded instruction of each address. Code that is written twice at the same address can therefore fail there and work on a console. RPCS3 also says nothing about cache flushes or real speed.
