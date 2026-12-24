# How the recompiler works on the PS3

DOSBox's `dynrec` core turns blocks of x86 code into calls and short instruction sequences. A backend writes these in the host's machine code. Ours is `core/src/cpu/core_dynrec/risc_ppc64be.h`.

## Rules of the platform

- **Only the text segment of the program is both writable and executable** for applications. Heap and data memory crash when executed. PROVEN by Salsa64 on a CECH-3011A with HEN; the same method is used by PSXONPS3 on CFW. The cache is a section without file content at the end of the text segment (`app/codecache.ld`), about 8.5 MB.
- Salsa64 reports one Evilnat 4.91 console where the first write to such a cache hung the thread (CLAIMED). So the app tests the cache at start, in a thread of its own, with a limit of two seconds. If the test hangs, fails or ended the app last time, the interpreter is used.
- After writing code: `dcbst` for each 128-byte line, `sync`, `icbi` for each line, `isync`.

## 64-bit registers with 32-bit pointers

- Compiled code may rely on 32-bit parameters being extended to 64 bits. The backend keeps the parameter registers r3-r10 clean, and clears the upper half after additions and sign extensions. Test builds (`DRC_CHECK_PARAMS`) stop at a call with a wrong parameter.
- A function pointer is the address of a descriptor `{code, TOC}`, not of code. Calls go straight to the code; the program has a single TOC.
- `lmw`/`stmw` are slow on the PPE and save only 32 bits, so registers are saved one at a time.

## Registers

| Register | Use |
|---|---|
| r3-r10 | parameters, results, temporary values |
| r14-r21 | eax to edi; memory always has the same value |
| r22 / r23 | eip / remaining cycles |
| r24 / r25 | operands or result of the last add, sub, cmp or logic instruction |
| r26 | result of the last inc or dec; value kept across the carry flag call in ADC and SBB |
| r27 | current block |
| r28 / r30 / r31 | FPU state / segment registers / x86 registers |
| r29 | address of the current memory operand |

## What makes the code fast

- x86 registers stay in PowerPC registers. Writes also go to memory, so C functions need no preparation; a function that changes registers makes the copies invalid.
- Memory accesses, push and pop use the page table directly. Only pages with a handler and accesses across a page end call a function; that code is outside the main path.
- The common instructions store their lazy flags in place, and compare plus conditional jump become one PowerPC compare and branch.
- At the end of a block the first instructions of both ways are examined. Flags that are overwritten there are not stored, or only on the way that needs them. The examined bytes behind the block count as part of the block, so changing them discards it.
- Blocks jump to each other directly. `PatchLink()` changes the jump when a link is made or removed. RET and indirect jumps look up the next block without leaving the generated code.

What is left in a 3D game (Network Q RAC Rally, qemu profile): 55 % generated code, 4 % flags for rotate instructions, 3 % the lookup after RET. FPU code without calls would not help this game.

## Automatic cycles

DOSBox's own control cuts the cycles to a third after every delay of 15 ms, which happens all the time on this console. The PS3 version measures the time per emulated cycle and the time for everything else and aims at 93 % of the available time (`core/src/dosbox.cpp`).

## Drawing on an SPE

Pictures with a palette are not converted by the PPE. `render.cpp` collects the addresses of the lines, `app/spu/draw.c` reads them by DMA, converts them and writes into video memory, and the RSX waits for its label before it scales the picture. Other picture formats, and pictures with a message or the on-screen keyboard over them, use the normal path. x86 code itself cannot be spread over SPEs: each instruction depends on the one before.

Mixing the sound takes under 1 % of the PPE time in the rally game, so it stays there.
