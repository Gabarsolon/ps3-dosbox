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
| r14-r21 | eax to edi; written to memory only when other code needs them |
| r22 / r23 | eip / remaining cycles |
| r24 / r25 / r26 | operands and result of the last instruction that set flags |
| r27 | host address of the guest memory at 1 MB |
| r28 | type of the flags in r24 to r26; 0 = the flags are in memory. Layout: see below |
| r29 | address of the current memory operand |
| f14-f31, cr2 | x87 values, result of the last x87 comparison; only inside a block |
| r30 | size of the memory that can be read without the page table; 0 while paging is on or A20 is off |
| r31 | x86 registers; the segment registers are reached from here too |

r28: bits 0-7 the type; bits 8-13 the type of a later inc or dec, which keeps the carry (its result is in r26); bit 14 the overflow flag if bit 15 is set; bit 16 the carry that adc or sbb used; bit 17 the carry flag if bit 19 is set. Shifts, rotates, bit tests and multiplications use the last two pairs. `dynrec_store_flags()` turns all this into DOSBox's lazy flags.

## What makes the code fast

- The common instructions are translated in `ppc64be_direct.h`. They work on the PowerPC registers above and call no function. The rest goes through the decoder of DOSBox.
- Changed x86 registers are written to memory before C functions, exceptions and the end of a run of blocks, not after each instruction.
- Flags stay in registers, also from one block to the next. The translator looks ahead: flags that are overwritten before use are not kept, and compare plus conditional jump become one PowerPC compare and branch.
- Programs of DOS extenders use segments that start at address 0. Their blocks are marked as flat: no segment base is added, and reads above 1 MB skip the page table. An instruction that loads DS or SS ends such a block, and the core translates again when the segments are different.
- Programs made with DJGPP (Quake) start their segments at another address and run with paging. Their blocks are flat too: the base is a constant in the code, and every access looks at the page table. The block remembers the base; blocks and the table of return targets are only used with the same one. If a page is missing, the C function of the rare case runs the program's page fault handler inside the access and goes on, so the registers need not be exact there. If a handler does something else for a long time, this mode is switched off.
- Common x87 instructions of flat blocks become FPU instructions (`ppc64be_x87.h`, `ppc64be_fpstate.h`). The top of the stack is a constant that is checked once per block. Values stay in f14 to f31, and FXCH only renames them. Changed values and tags are written to memory at the end of the block and before other code needs them. FIST is made for the rounding mode of the moment, which is part of the check. Loading the control word ends the block.
- String moves and fills go page by page instead of element by element, also into the video memory window of 256-color modes.
- Other memory accesses, push and pop use the page table directly. Only pages with a handler and accesses across a page end call a function; that code is outside the main path.
- The examined bytes behind a block count as part of the block, so changing them discards it.
- A conditional jump at the start of a block does not know the flags. The translator looks at the type that is there at that moment, compares for this type and checks it first; other types take the decoder's way.
- A loop that copies words one by one (`mov reg,[esi]`, `mov [edi],reg`) runs as one C function for all but the last word.
- Loops that draw textured pixels (`ppc64be_pixel.h`): an index from some bits of one or two counters, a byte from the texture, maybe left out if it is 0, a store, steps. The translator recognizes the shape, not one game's bytes, and puts a tight loop for all pixels but the last one in front of the normal code. The largest index is known, so the texture is checked once; in a row the page of the screen is looked up once. 7 to 8 PowerPC instructions per pixel instead of 36. Cycles are counted exactly as before, so interrupts come at the same places: all compared pictures of the rally game are the same with and without it.
- Blocks jump to each other directly. `PatchLink()` changes the jump when a link is made or removed. RET and indirect jumps in flat programs find the next block in a small table.

In the rally game this takes about 4.4 PowerPC instructions per DOS instruction (counted in qemu before the last additions).

SETcc no longer leaves the generated code, so interrupts come at slightly different times than in 0.2.0. Pictures of a test run can therefore differ from that version. With the old timing imitated, all compared pictures were the same.

## Programs that change their own code

Many inner loops of DOS games (Duke Nukem 3D at 640x480, for example) write numbers into their own instructions: steps, table addresses, shift counts.

- The page handler counts for each byte how often it changed. Only bytes that got another value count, not their neighbours in the same write.
- An instruction whose 32-bit address or immediate has changed before reads this number from the code each time (`ins.disp_host`, `ins.imm_host`). A new change of these bytes then does not discard the block.
- The scanner for needed flags does not look at such numbers, so they do not force the flags into memory.
- `adc` and `sbb` of all sizes take the carry from the registers and hand it on to the next `adc`, `sbb`, `jc` or `jnc`.
- A block that changes its own opcodes is left at once and translated again. This also works if the block goes over the end of a page, if the write does, and with paging if the program writes through a second linear address. The random programs of `gen_cpu_test.py` found faults in all three cases; they were also in 0.4.4 and in the original DOSBox core. No fault in a game is known from them.
- A scheduled block cannot stop at a write. If the translator sees that a block writes to itself, the block is not scheduled. If it happens anyway, through a register, the block goes on to its end with the old code once, and later blocks at this address are not scheduled.

## Order of the instructions

The PPE starts instructions strictly in order, up to two per cycle. A simple result is ready after 2 cycles, a loaded value after 5, and reading a value that was just stored costs about 50. `ppc64be_sched.h` goes over each finished block of a flat program and, for every stretch without jumps:

- folds known addresses: such reads need no check, and writes to one page share the page table lookup;
- uses a value that was just stored to a known address instead of loading it;
- drops results that nobody uses;
- with paging, lets accesses near each other (same register or constant page) share one lookup;
- gives temporary values other registers and orders everything by the longest way to the end;
- loads before the address check is finished. The address is cut to the size of the guest memory first, and the memory is allocated large enough, so this load is always valid.

The guest registers are not exact at each memory access then. That is safe because no access raises an exception in these blocks: without paging none can, and with paging the handler runs inside the access. One case is left: a write that changes the running block, see above. The test for "running block" uses EIP, so the code for rare cases stores EIP before a write; until 0.4.3 it did not, and Duke Nukem 3D quit.

The code for rare cases saves the temporary registers that the stretch chose itself. A temporary register from before the stretch is lost behind the first such access and must not be read again; until 0.4.3 it was, and Doom drew wrong textures. If there are not enough registers, the stretch is tried again with less sharing, then in the old order, and else stays as it was (about 3 % of the executed code in the rally game).

A temporary register that only passes through a stretch, such as a prepared argument of a function, must not be given to another value. This was missing until 0.4.4; no fault in a game is known from it.

The rally game at fixed 160000 cycles took 63 % of the PPE time without this pass and 45 % with it (PROVEN, console).

## Automatic cycles

DOSBox's own control cuts the cycles to a third after every delay of 15 ms, which happens all the time on this console. The PS3 version measures the time per emulated cycle and the time for everything else and aims at 97 % of the available time (`core/src/dosbox.cpp`).

## Drawing on an SPE

Pictures with a palette are not converted by the PPE. `render.cpp` collects the addresses of the lines, `app/spu/draw.c` reads them by DMA, converts them and writes into video memory, and the RSX waits for its label before it scales the picture. Other picture formats, and pictures with a message or the on-screen keyboard over them, use the normal path. x86 code itself cannot be spread over SPEs: each instruction depends on the one before.

Mixing the sound takes under 1 % of the PPE time in the rally game, so it stays there.
