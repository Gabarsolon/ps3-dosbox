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
| r26 | value kept across the carry flag call in ADC and SBB |
| r27 | current block |
| r28 / r30 / r31 | FPU state / segment registers / x86 registers |
| r29 | address of the current memory operand |

## Ideas for more speed

Measure on a console first. The newer dosbox-wii backend (late 2026) has these: joining compare and branch, direct links between blocks, memory access without a call, x86 registers kept in PowerPC registers, FPU instructions without a call. PPE specific: avoid shifts by a register count, they are microcoded.
