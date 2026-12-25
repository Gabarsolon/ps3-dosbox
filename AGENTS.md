# ps3-dosbox: rules for helpers

Goal: DOS games on the PS3 at a good speed, with the recompiler. Owner: Gabarsolon. Console: PS3 slim CECH-25xx, CFW Evilnat 4.93 + Cobra.

## Rules

- Do not install or send anything to the console without the owner's explicit OK for that build. Install packages only from the idle XMB, never while a game or app runs.
- Startup messages of the console (disk check, error report to Sony, and similar): the answer is always NO. Never confirm them: no disk check or repair, no report. Close them with Circle or "No", and look at the TV picture before and after every button press. If a message has no such way out, stop and ask the owner.
- Look at the TV picture before sending `/play.ps3` or any button. webMAN may press buttons itself to start an app, and those can confirm a message that is open. Status "(XMB)" does not mean that no message is open.
- The app stays a normal application: no flash, firmware or hypervisor writes, no kernel patches.
- Label claims in docs PROVEN / INFERRED / CLAIMED / UNKNOWN. An emulator result is not a console result.
- Ask before publishing releases or tags. Test programs and commits are fine.
- Everything local (test distro, emulator copy, scratch scripts) goes in `local_only/`, which git ignores. No Sony files and no commercial games in git.
- License: GPL-2.0-or-later. Name the source of copied code in `docs/SOURCES.md`.

## Work flow

1. Change the backend or the core.
2. Build and run the recompiler tests (`docs/BUILDING.md`), with seeds that were not used before (1 to 1053 are used). For changes in the backend also run some programs in RPCS3.
3. Build the package with `tools/build_ps3_app.py`.
4. After a milestone: `python -I tools/update_progress.py --note "..." --set "<stage>=<percent>"`.

## Things that cost time

- Read a function's address through `ppc_code32()`: the compiler otherwise drops functions that only generated code calls.
- PS3DK's `sys/stat.h` removes `st_mtime` and friends; `core/libretro/ps3_compat.h` brings them back.
- Many x86 flags are undefined after some instructions. The test generator hides those; a new difference in flags only may be one of them.
- Frame rate: use "pictures/s" of the test scripts (`VGA_CountedFrames()`, also behind L3). Runs of the game's drawing loop (`watch <address>`) also count pictures that are drawn again unchanged; "changes/s" also counts half-drawn ones. A frame of the PC test runner is shorter than 1/60 s, so take rates from the console.
- The rally game starts with the smallest window and low quality. Measure at the highest settings too (Game Options, Visual Display).
- A program's own address differs between emulators, so a test must not save it. Test runs at the same time need separate folders for the files the game writes.
- RPCS3 needs the text segment marked writable in the ELF file. Programs that change their own code give wrong results there.
- The app cannot restart into its own `EBOOT.BIN` (signed for the XMB): the console ends in the XMB, and `sceNpDrmProcessExitSpawn2` returns 80029530. It restarts into `USRDIR/DOSBOX.SELF`, the same program with a plain signature. PROVEN on the console with 0.4.3. RPCS3 accepts all three, so it does not show this fault.
- An SPE program ends with `sys_spu_thread_exit()`. Returning from `main()` hangs the app at its end. After a run in RPCS3 look for `fatal` in its log and check that the process finished.
