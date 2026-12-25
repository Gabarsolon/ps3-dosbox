# Sources and credits

| Part | From | Version |
|---|---|---|
| DOSBox core | [libretro/dosbox-svn](https://github.com/libretro/dosbox-svn), DOSBox by the DOSBox Team | commit `cde336e86fb71a036a560912f6fa19aa6aa3ac41` (SVN r4494) |
| libretro-common (`core/libretro/deps/common`) | [libretro/libretro-common](https://github.com/libretro/libretro-common) | commit `fa8a1b572a444fcb552007019f8caf68281108aa` |
| PowerPC recompiler backend that ours is based on | jmarsh; fixes by retro100 and dborth in [dosbox-wii](https://github.com/dborth/dosbox-wii) | commit `00c5d194d6` |
| Code cache in the text segment, test of generated code at start | Salsa64 (`docs/jit-ppe.md`, `src/platform/ps3/rec_cache.c`) | GPL-2.0-or-later |
| Icon (`app/assets/ICON0.PNG`) | DOSBox (`core/src/dosbox.ico`), designed by Ido Beeri | GPL-2.0-or-later |
| Sound buffer idea | PSXONPS3 (`ps3/src/audio.c`) | GPL-2.0 |
| SDK | PS3DK v0.26.0 | |

## Changes to the DOSBox core

- `src/cpu/core_dynrec/risc_ppc64be.h`: new backend for big-endian 64-bit PowerPC.
- `src/cpu/core_dynrec.cpp`, `src/cpu/dyn_cache.h`, `libretro/dynarec.h`: select it; code cache in the text segment.
- `src/cpu/core_dynrec/decoder_basic.h`, `decoder_opcodes.h`: read constants inside DOS code as little endian; extend 8 and 16-bit parameters.
- `include/cpu.h`: `cpu.direction` is 32 bits wide.
- `include/config.h`, `libretro/ps3_compat.h`, `libretro/ps3_libc.c`: PS3DK's C library.
- `libretro/co_ppc64be.c`: own coroutine switch, because libco keeps its code in a data array.
- `libretro/Makefile.libretro`, `PS3_CORE` in `libretro/libretro.cpp`, `libretro_gfx.cpp`, `libretro_core_options.h` and `src/dosbox.cpp`: the core for RetroArch, built with PSL1GHT. RetroArch and RetroRSX are not part of this repository.
- Two errors that every recompiler backend of this core has, found by the tests here:
  - `SAHF` dropped the overflow flag of the instruction before it.
  - `IMUL` reported an overflow for results of exactly -32768, 32767 and the 32-bit limits.
