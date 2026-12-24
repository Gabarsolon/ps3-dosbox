/*
 *  Copyright (C) 2002-2021  The DOSBox Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License along
 *  with this program; if not, write to the Free Software Foundation, Inc.,
 *  51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 */

/*
	Big-endian PowerPC backend for CPUs running in 64-bit mode with the ELFv1
	calling convention: the PS3 PPE (32-bit pointers) and ppc64 Linux
	(64-bit pointers, used for the automatic tests).

	Based on the 32-bit PowerPC backend by jmarsh, with fixes by retro100 and
	dborth (DOSBox Wii). What differs from 32-bit PowerPC:

	- Registers hold 64 bits. add, neg, extsb... leave rubbish in the upper
	  half, and compiled code may rely on 32-bit arguments being zero-extended.
	  Rule used here: the parameter registers (r3-r10) are always clean,
	  except for the result of an inlined ALU operation in FC_RETOP, which is
	  only ever stored or copied (gen_mov_regs cleans while copying).
	  FC_ADDR may be dirty, it is copied into a parameter before use.
	- A C function pointer points to a descriptor, not to code.
	- The stack frame, LR slot and saved registers are 64-bit.
	- lmw/stmw are microcoded on the PPE (and drop the upper halves).

	All code and data addressed by the recompiler has to live below 2 GB, and
	the code cache within 32 MB of the program code.
*/

// try to use non-flags generating functions if possible
#define DRC_FLAGS_INVALIDATION
// try to replace _simple functions by code
#define DRC_FLAGS_INVALIDATION_DCODE

// calling convention modifier
#define DRC_CALL_CONV	/* nothing */
#define DRC_FC			/* nothing */

// use FC_REGS_ADDR to hold the address of "cpu_regs" and to access it using FC_REGS_ADDR
#define DRC_USE_REGS_ADDR
// use FC_SEGS_ADDR to hold the address of "Segs" and to access it using FC_SEGS_ADDR
#define DRC_USE_SEGS_ADDR

// immediates in guest memory are little endian, the host is not
#define DRC_GUEST_IMM_SWAPPED
// the callee relies on properly extended small parameters
#define DRC_EXTEND_PARAMS

// register mapping
typedef Bit8u HostReg;

#define HOST_R0  0
#define HOST_R1  1
#define HOST_R2  2
#define HOST_R3  3
#define HOST_R4  4
#define HOST_R5  5
#define HOST_R6  6
#define HOST_R7  7
#define HOST_R8  8
#define HOST_R9  9
#define HOST_R10 10
#define HOST_R26 26 // generic non-volatile (used for inline adc/sbb)
#define HOST_R27 27 // points to current CacheBlockDynRec (decode.block)
#define HOST_R28 28 // points to fpu
#define HOST_R29 29 // FC_ADDR
#define HOST_R30 30 // points to Segs
#define HOST_R31 31 // points to cpu_regs

static const HostReg RegParams[] = {
	HOST_R3, HOST_R4, HOST_R5, HOST_R6,
	HOST_R7, HOST_R8, HOST_R9, HOST_R10
};

#if C_FPU
#include "fpu.h"
#endif

// register that holds function return values
#define FC_RETOP HOST_R3

// register used for address calculations, preserved across function calls
#define FC_ADDR HOST_R29

// register that points to Segs[]
#define FC_SEGS_ADDR HOST_R30
// register that points to cpu_regs[]
#define FC_REGS_ADDR HOST_R31

// register that holds the first parameter
#define FC_OP1 HOST_R3

// register that holds the second parameter
#define FC_OP2 HOST_R4

// special register that holds the third parameter for _R3 calls (byte accessible)
#define FC_OP3 HOST_R5

// registers that hold byte-accessible temporary values
#define FC_TMP_BA1 FC_OP2
#define FC_TMP_BA2 FC_OP1

// temporary register for LEA
#define TEMP_REG_DRC HOST_R10

// instruction encoders
#define PPC_IMM(op, regsd, rega, imm)           ((((Bit32u)(op))<<26)|(((Bit32u)(regsd))<<21)|(((Bit32u)(rega))<<16)|(((Bit32u)(imm))&0xFFFF))
#define PPC_EXT(regsd, rega, regb, op, rc)      ((31u<<26)|(((Bit32u)(regsd))<<21)|(((Bit32u)(rega))<<16)|(((Bit32u)(regb))<<11)|(((Bit32u)(op))<<1)|(rc))
#define PPC_RLW(op, regs, rega, sh, mb, me, rc) ((((Bit32u)(op))<<26)|(((Bit32u)(regs))<<21)|(((Bit32u)(rega))<<16)|(((Bit32u)(sh))<<11)|(((Bit32u)(mb))<<6)|(((Bit32u)(me))<<1)|(rc))

#define IMM_OP(op, regsd, rega, imm)           cache_addd(PPC_IMM(op, regsd, rega, imm))
#define EXT_OP(regsd, rega, regb, op, rc)      cache_addd(PPC_EXT(regsd, rega, regb, op, rc))
#define RLW_OP(op, regs, rega, sh, mb, me, rc) cache_addd(PPC_RLW(op, regs, rega, sh, mb, me, rc))

#define PPC_NOP   0x60000000u
#define PPC_BLR   0x4E800020u
#define PPC_BCTR  0x4E800420u
#define PPC_BCTRL 0x4E800421u

// 32-bit form of a host address
static INLINE Bit32u ppc_addr32(const volatile void* p) {
	Bitu a=(Bitu)p;
#if UINTPTR_MAX > 0xFFFFFFFFu
	if (GCC_UNLIKELY(a>0x7FFFFFFFu)) E_Exit("DYNREC: address out of range");
#endif
	return (Bit32u)a;
}

// address of the first instruction of a C function
static INLINE Bit32u ppc_code32(const void* func) {
	// the compiler must not see that this reads from a function: it would treat
	// the function as unused and drop it
	__asm__ volatile("" : "+r"(func) : : "memory");
	return (Bit32u)*(const Bitu*)func;
}

// clear the upper half of a register
static INLINE void gen_clean_reg(HostReg reg) {
	RLW_OP(21, reg, reg, 0, 0, 31, 0); // clrlwi reg,reg,0
}

// clean the register if compiled code may see it
static INLINE void gen_clean_param(HostReg reg) {
	if (reg<=HOST_R10) gen_clean_reg(reg);
}

// sign-extend a 32bit value for a signed parameter
static INLINE void gen_extend_signed_param(HostReg reg) {
	EXT_OP(reg, reg, 0, 986, 0); // extsw reg,reg
}

// move a full register from reg_src to reg_dst
static void gen_mov_regs(HostReg reg_dst,HostReg reg_src) {
	if (reg_dst != reg_src) RLW_OP(21, reg_src, reg_dst, 0, 0, 31, 0); // clrlwi dst,src,0
}

// move a 16bit constant value into dest_reg
// the upper 16bit of the destination register may be destroyed
static void gen_mov_word_to_reg_imm(HostReg dest_reg,Bit16u imm) {
	if (imm & 0x8000) {
		IMM_OP(14, dest_reg, 0, 0);          // li dest,0
		IMM_OP(24, dest_reg, dest_reg, imm); // ori dest,dest,imm
	} else {
		IMM_OP(14, dest_reg, 0, imm);        // li dest,imm
	}
}

// address of the cache block being generated, r27 holds it at runtime
static Bit32u block_ptr;

// find a base register for a host address, addr is changed into the offset
static HostReg INLINE gen_addr(Bit32s &addr,HostReg dest) {
	Bit32s off;

	if ((Bit16s)addr == addr) return HOST_R0;

	off = addr - (Bit32s)ppc_addr32(&Segs);
	if ((Bit16s)off == off) {
		addr = off;
		return FC_SEGS_ADDR;
	}

	off = addr - (Bit32s)ppc_addr32(&cpu_regs);
	if ((Bit16s)off == off) {
		addr = off;
		return FC_REGS_ADDR;
	}

	if (block_ptr) {
		off = addr - (Bit32s)block_ptr;
		if ((Bit16s)off == off) {
			addr = off;
			return HOST_R27;
		}
	}

#if C_FPU
	off = addr - (Bit32s)ppc_addr32(&fpu);
	if ((Bit16s)off == off) {
		addr = off;
		return HOST_R28;
	}
#endif

	IMM_OP(15, dest, 0, ((Bit32u)addr+0x8000u)>>16); // lis dest, addr@ha
	addr = (Bit16s)addr;
	return dest;
}

// move a 32bit constant value into dest_reg
static void gen_mov_dword_to_reg_imm(HostReg dest_reg,Bit32u imm) {
	Bit32s val = (Bit32s)imm;
	if ((Bit16s)val == val) {
		IMM_OP(14, dest_reg, 0, val);                    // li dest,imm
	} else {
		IMM_OP(15, dest_reg, 0, imm>>16);                // lis dest,imm@h
		if (imm & 0xFFFF)
			IMM_OP(24, dest_reg, dest_reg, imm);         // ori dest,dest,imm@l
	}
	if (val < 0) gen_clean_reg(dest_reg);
}

// load a host address into dest_reg
static void gen_mov_addr_to_reg(HostReg dest_reg,Bit32u address) {
	Bit32s addr = (Bit32s)address;
	HostReg ld = gen_addr(addr, dest_reg);
	if (addr || ld != dest_reg) IMM_OP(14, dest_reg, ld, addr); // addi dest,ld,addr@l
}

// move a 32bit (dword==true) or 16bit (dword==false) value from memory into dest_reg
// 16bit moves may destroy the upper 16bit of the destination register
static void gen_mov_word_to_reg(HostReg dest_reg,void* data,bool dword) {
	Bit32s addr = (Bit32s)ppc_addr32(data);
	HostReg ld = gen_addr(addr, dest_reg);
	IMM_OP(dword ? 32:40, dest_reg, ld, addr);  // lwz/lhz dest, addr@l(ld)
}

// move a 32bit (dword==true) or 16bit (dword==false) little endian value
// from host memory into dest_reg
static void gen_mov_LE_word_to_reg(HostReg dest_reg,void* data,bool dword) {
	gen_mov_addr_to_reg(dest_reg, ppc_addr32(data));
	EXT_OP(dest_reg, 0, dest_reg, dword ? 534 : 790, 0); // lwbrx/lhbrx dest, 0, dest
}

// move an 8bit constant value into dest_reg
// the upper 24bit of the destination register can be destroyed
static void gen_mov_byte_to_reg_low_imm(HostReg dest_reg,Bit8u imm) {
	gen_mov_word_to_reg_imm(dest_reg, imm);
}
static void gen_mov_byte_to_reg_low_imm_canuseword(HostReg dest_reg,Bit8u imm) {
	gen_mov_word_to_reg_imm(dest_reg, imm);
}

// move 32bit (dword==true) or 16bit (dword==false) of a register into memory
static void gen_mov_word_from_reg(HostReg src_reg,void* dest,bool dword) {
	Bit32s addr = (Bit32s)ppc_addr32(dest);
	HostReg ld = gen_addr(addr, HOST_R8);
	if (GCC_UNLIKELY(ld == HOST_R8 && src_reg == HOST_R8)) E_Exit("DYNREC: store source clobbered");
	IMM_OP(dword ? 36 : 44, src_reg, ld, addr);  // stw/sth src,addr@l(ld)
}

// move an 8bit value from memory into dest_reg
// the upper 24bit of the destination register can be destroyed
static void gen_mov_byte_to_reg_low(HostReg dest_reg,void* data) {
	Bit32s addr = (Bit32s)ppc_addr32(data);
	HostReg ld = gen_addr(addr, dest_reg);
	IMM_OP(34, dest_reg, ld, addr);  // lbz dest,addr@l(ld)
}
static void gen_mov_byte_to_reg_low_canuseword(HostReg dest_reg,void* data) {
	gen_mov_byte_to_reg_low(dest_reg, data);
}

// move the lowest 8bit of a register into memory
static void gen_mov_byte_from_reg_low(HostReg src_reg,void* dest) {
	Bit32s addr = (Bit32s)ppc_addr32(dest);
	HostReg ld = gen_addr(addr, HOST_R8);
	if (GCC_UNLIKELY(ld == HOST_R8 && src_reg == HOST_R8)) E_Exit("DYNREC: store source clobbered");
	IMM_OP(38, src_reg, ld, addr);  // stb src_reg,addr@l(ld)
}

// convert an 8bit word to a 32bit dword
// the register is zero-extended (sign==false) or sign-extended (sign==true)
static void gen_extend_byte(bool sign,HostReg reg) {
	if (sign) {
		EXT_OP(reg, reg, 0, 954, 0); // extsb reg,reg
		gen_clean_param(reg);
	} else RLW_OP(21, reg, reg, 0, 24, 31, 0); // clrlwi reg,reg,24
}

// convert a 16bit word to a 32bit dword
// the register is zero-extended (sign==false) or sign-extended (sign==true)
static void gen_extend_word(bool sign,HostReg reg) {
	if (sign) {
		EXT_OP(reg, reg, 0, 922, 0); // extsh reg,reg
		gen_clean_param(reg);
	} else RLW_OP(21, reg, reg, 0, 16, 31, 0); // clrlwi reg,reg,16
}

// add a 32bit value from memory to a full register
static void gen_add(HostReg reg,void* op) {
	gen_mov_word_to_reg(HOST_R8, op, true); // r8 = *(Bit32u*)op
	EXT_OP(reg, reg, HOST_R8, 266, 0);      // add reg,reg,r8
	gen_clean_param(reg);
}

// add a 32bit little endian value from host memory to a full register
static void gen_add_LE(HostReg reg,void* op) {
	gen_mov_LE_word_to_reg(HOST_R8, op, true);
	EXT_OP(reg, reg, HOST_R8, 266, 0);      // add reg,reg,r8
	gen_clean_param(reg);
}

// add without cleaning the upper half
static INLINE void gen_add_imm_raw(HostReg reg,Bit32u imm) {
	if ((Bit16s)imm != (Bit32s)imm)
		IMM_OP(15, reg, reg, (imm+0x8000u)>>16); // addis reg,reg,imm@ha
	if ((Bit16s)imm)
		IMM_OP(14, reg, reg, imm);               // addi reg,reg,imm@l
}

// add a 32bit constant value to a full register
static void gen_add_imm(HostReg reg,Bit32u imm) {
	if (!imm) return;
	gen_add_imm_raw(reg, imm);
	gen_clean_param(reg);
}

// and a 32bit constant value with a full register
static void gen_and_imm(HostReg reg,Bit32u imm) {
	if (imm == 0xFFFFFFFF) return;
	if (!imm) {
		gen_mov_word_to_reg_imm(reg, 0);
		return;
	}
	// one contiguous run of ones
	Bit32u low = imm & (0u-imm);
	if (!((imm + low) & imm)) {
		RLW_OP(21, reg, reg, 0, __builtin_clz(imm), 31-__builtin_ctz(imm), 0); // rlwinm
		return;
	}
	if (!(imm >> 16)) {
		IMM_OP(28, reg, reg, imm); // andi. reg,reg,imm
		return;
	}
	gen_mov_dword_to_reg_imm(HOST_R0, imm);
	EXT_OP(reg, reg, HOST_R0, 28, 0); // and reg,reg,r0
}

// move a 32bit constant value into memory
static void gen_mov_direct_dword(void* dest,Bit32u imm) {
	gen_mov_dword_to_reg_imm(HOST_R9, imm);
	gen_mov_word_from_reg(HOST_R9, dest, true);
}

// move an address into memory; the decoder uses this once, at the start
// of a block, to store the address of the block
static void INLINE gen_mov_direct_ptr(void* dest,Bitu imm) {
	block_ptr = 0;
	gen_mov_dword_to_reg_imm(HOST_R27, ppc_addr32((void*)imm));
	// this will be used to look-up the linked blocks
	block_ptr = (Bit32u)imm;
	Bit32s addr = (Bit32s)ppc_addr32(dest);
	HostReg ld = gen_addr(addr, HOST_R8);
	IMM_OP(sizeof(void*)==8 ? 62 : 36, HOST_R27, ld, addr); // std/stw r27,dest
}

// add a 32bit (dword==true) or 16bit (dword==false) constant value to a 32bit memory value
static void gen_add_direct_word(void* dest,Bit32u imm,bool dword) {
	Bit32s addr = (Bit32s)ppc_addr32(dest);

	if (!dword) {
		imm &= 0xFFFF;
		addr += 2;
	}
	if (!imm) return;

	HostReg ld = gen_addr(addr, HOST_R8);
	IMM_OP(dword ? 32 : 40, HOST_R9, ld, addr); // lwz/lhz r9, addr@l(ld)
	if (dword) gen_add_imm_raw(HOST_R9, imm);
	else IMM_OP(14, HOST_R9, HOST_R9, imm);     // addi r9,r9,imm@l
	IMM_OP(dword ? 36 : 44, HOST_R9, ld, addr); // stw/sth r9, addr@l(ld)
}

// subtract a 32bit (dword==true) or 16bit (dword==false) constant value from a 32-bit memory value
static void gen_sub_direct_word(void* dest,Bit32u imm,bool dword) {
	gen_add_direct_word(dest, 0u-imm, dword);
}

// effective address calculation, destination is dest_reg
// scale_reg is scaled by scale (scale_reg*(2^scale)) and
// added to dest_reg, then the immediate value is added
static INLINE void gen_lea(HostReg dest_reg,HostReg scale_reg,Bitu scale,Bits imm) {
	if (scale) {
		RLW_OP(21, scale_reg, HOST_R8, scale, 0, 31-scale, 0); // slwi r8,scale_reg,scale
		scale_reg = HOST_R8;
	}
	gen_add_imm_raw(dest_reg, (Bit32u)imm);
	EXT_OP(dest_reg, dest_reg, scale_reg, 266, 0); // add dest,dest,scaled
	gen_clean_param(dest_reg);
}

// effective address calculation, destination is dest_reg
// dest_reg is scaled by scale (dest_reg*(2^scale)),
// then the immediate value is added
static INLINE void gen_lea(HostReg dest_reg,Bitu scale,Bits imm) {
	if (scale) RLW_OP(21, dest_reg, dest_reg, scale, 0, 31-scale, 0); // slwi dest,dest,scale
	gen_add_imm(dest_reg, (Bit32u)imm);
}

#ifdef DRC_CHECK_PARAMS
// test builds: trap if a parameter breaks the calling convention
static void gen_check_param(HostReg reg) {
	cache_addd((30u<<26)|((Bit32u)reg<<21)|(1u<<5)|(1u<<1)); // srdi r0,reg,32
	IMM_OP(3, 24, 0, 0); // twnei r0,0
}
#endif

// write a call into a slot of four instructions, returns the used size
static Bitu do_gen_call(void* func,Bit32u* pos,bool pad) {
	Bit32u f = ppc_code32(func);
	Bit32s off = (Bit32s)(f - ppc_addr32(pos));

	// relative branches are limited to +/- 32MB
	if (off < 0x02000000 && off >= -0x02000000) {
		pos[0] = 0x48000001 | (off & 0x03FFFFFC); // bl func
		if (!pad) return 4;
		pos[1] = 0x4800000C;                      // b 12+
		pos[2] = pos[3] = PPC_NOP;
		return 16;
	}

	pos[0] = PPC_IMM(15, HOST_R8, 0, f>>16);     // lis r8,func@h
	pos[1] = PPC_IMM(24, HOST_R8, HOST_R8, f);   // ori r8,r8,func@l
	pos[2] = PPC_EXT(HOST_R8, 9, 0, 467, 0);     // mtctr r8
	pos[3] = PPC_BCTRL;
	return 16;
}

// generate a call to a parameterless function
static void INLINE gen_call_function_raw(void * func,bool replaceable=true) {
	cache.pos += do_gen_call(func, (Bit32u*)cache.pos, replaceable);
}

// generate a call to a function with paramcount parameters
// note: the parameters are loaded in the architecture specific way
// using the gen_load_param_ functions below
static INLINE const Bit8u* gen_call_function_setup(void * func,Bitu paramcount,bool replaceable=false) {
#ifdef DRC_CHECK_PARAMS
	for (Bitu i=0;i<paramcount;i++) if (paramcount<3 || i>1) gen_check_param(RegParams[i]);
#endif
	const Bit8u* proc_addr=cache.pos;
	gen_call_function_raw(func, replaceable);
	return proc_addr;
}

// load an immediate value as param'th function parameter
static void INLINE gen_load_param_imm(Bitu imm,Bitu param) {
	gen_mov_dword_to_reg_imm(RegParams[param], (Bit32u)imm);
}

// load an address as param'th function parameter
static void INLINE gen_load_param_addr(Bitu addr,Bitu param) {
	gen_mov_addr_to_reg(RegParams[param], ppc_addr32((void*)addr));
}

// load a host-register as param'th function parameter
static void INLINE gen_load_param_reg(Bitu reg,Bitu param) {
	RLW_OP(21, reg, RegParams[param], 0, 0, 31, 0); // clrlwi param,reg,0
}

// load a value from memory as param'th function parameter
static void INLINE gen_load_param_mem(Bitu mem,Bitu param) {
	gen_mov_word_to_reg(RegParams[param], (void*)mem, true);
}

// jump to an address pointed at by ptr, offset is in imm
static void gen_jmp_ptr(void * ptr,Bits imm=0) {
	const Bitu ldop = sizeof(void*)==8 ? 58 : 32;    // ld/lwz
	Bit32s addr = (Bit32s)ppc_addr32(ptr);
	HostReg ld = gen_addr(addr, HOST_R8);
	IMM_OP(ldop, HOST_R8, ld, addr);                 // r8 = *(void**)ptr
	if ((Bit16s)imm != imm) E_Exit("DYNREC: jump offset out of range");
	IMM_OP(ldop, HOST_R8, HOST_R8, imm);             // r8 = *(void**)(r8+imm)
	EXT_OP(HOST_R8, 9, 0, 467, 0);                   // mtctr r8
	cache_addd(PPC_BCTR);
}

// conditional jump if register is zero
// the destination is set by gen_fill_branch() later
static const Bit8u* gen_create_branch_on_zero(HostReg reg,bool dword) {
	if (!dword) IMM_OP(28, reg, HOST_R0, 0xFFFF); // andi. r0,reg,0xFFFF
	else IMM_OP(11, 0, reg, 0);                   // cmpwi cr0,reg,0

	IMM_OP(16, 0x0C, 2, 0); // beq
	return cache.pos-4;
}

// conditional jump if register is nonzero
// the destination is set by gen_fill_branch() later
static const Bit8u* gen_create_branch_on_nonzero(HostReg reg,bool dword) {
	if (!dword) IMM_OP(28, reg, HOST_R0, 0xFFFF); // andi. r0,reg,0xFFFF
	else IMM_OP(11, 0, reg, 0);                   // cmpwi cr0,reg,0

	IMM_OP(16, 0x04, 2, 0); // bne
	return cache.pos-4;
}

// calculate relative offset and fill it into the location pointed to by data
static void gen_fill_branch(const Bit8u* data) {
	Bits len = cache.pos-data;
	if (GCC_UNLIKELY(len >= 0x8000 || len < 0)) E_Exit("DYNREC: branch out of range");
	((Bit16u*)data)[1] = (Bit16u)(len & 0xFFFC);
}

// conditional jump if register is nonzero
// for isdword==true the 32bit of the register are tested
// for isdword==false the lowest 8bit of the register are tested
static const Bit8u* gen_create_branch_long_nonzero(HostReg reg,bool isdword) {
	if (!isdword) IMM_OP(28, reg, HOST_R0, 0xFF); // andi. r0,reg,0xFF
	else IMM_OP(11, 0, reg, 0);                   // cmpwi cr0,reg,0

	IMM_OP(16, 0x04, 2, 0); // bne
	return cache.pos-4;
}

// compare 32bit-register against zero and jump if value less/equal than zero
static const Bit8u* gen_create_branch_long_leqzero(HostReg reg) {
	IMM_OP(11, 0, reg, 0);  // cmpwi cr0,reg,0
	IMM_OP(16, 0x04, 1, 0); // ble
	return cache.pos-4;
}

// calculate long relative offset and fill it into the location pointed to by data
static void gen_fill_branch_long(const Bit8u* data) {
	gen_fill_branch(data);
}

// make written code visible to the instruction fetch
#define PPC_CACHE_LINE 128
static void ppc_flush_code(const Bit8u* start,Bitu size) {
	Bitu first = (Bitu)start & ~(Bitu)(PPC_CACHE_LINE-1);
	Bitu end = (Bitu)start+size;
	Bitu p;
	for (p=first;p<end;p+=PPC_CACHE_LINE) __asm__ volatile("dcbst 0,%0" : : "r"(p) : "memory");
	__asm__ volatile("sync" : : : "memory");
	for (p=first;p<end;p+=PPC_CACHE_LINE) __asm__ volatile("icbi 0,%0" : : "r"(p) : "memory");
	__asm__ volatile("sync; isync" : : : "memory");
}

static void cache_block_closing(const Bit8u* block_start,Bitu block_size) {
	ppc_flush_code(block_start, block_size);
}

static void cache_block_before_close(void) { }

// jump to code
static void gen_jump_code(Bit32u target) {
	Bit32s off = (Bit32s)(target - ppc_addr32(cache.pos));
	if (GCC_UNLIKELY(off >= 0x02000000 || off < -0x02000000)) E_Exit("DYNREC: code cache too far away");
	cache_addd(0x48000000 | (off & 0x03FFFFFC)); // b target
}

// stack frame: 112 bytes ABI area (linkage and parameter save), then r26-r31
#define PPC_FRAME_SIZE 176
#define PPC_FRAME_REGS 112

// descriptor that makes the generated entry code callable from C
// (runcode_descriptor is defined in dyn_cache.h)

// gen_run_code is assumed to be called exactly once, gen_return_function() jumps back to it
static Bit32u epilog_addr;
static Bit32u getCF_glue;

static void gen_load_base(HostReg reg,const volatile void* base) {
	Bit32u a = ppc_addr32(base);
	IMM_OP(15, reg, 0, a>>16);  // lis reg,base@h
	IMM_OP(24, reg, reg, a);    // ori reg,reg,base@l
}

static void gen_run_code(void) {
	Bitu i, toc;
	__asm__ volatile("mr %0,2" : "=r"(toc));
	runcode_descriptor[0] = (Bitu)cache.pos;
	runcode_descriptor[1] = toc;
	runcode_descriptor[2] = 0;
	__asm__ volatile("" : : "r"(runcode_descriptor) : "memory");
	block_ptr = 0;

	// prolog
	EXT_OP(HOST_R0, 8, 0, 339, 0);                              // mflr r0
	IMM_OP(62, HOST_R0, HOST_R1, 16);                           // std r0,16(r1)
	IMM_OP(62, HOST_R1, HOST_R1, (Bit32u)(-PPC_FRAME_SIZE)|1);  // stdu r1,-framesize(r1)
	for (i=0;i<6;i++) IMM_OP(62, HOST_R26+i, HOST_R1, PPC_FRAME_REGS+i*8); // std
	EXT_OP(FC_OP1, 9, 0, 467, 0);                               // mtctr r3

	gen_load_base(FC_SEGS_ADDR, &Segs);
	gen_load_base(FC_REGS_ADDR, &cpu_regs);
#if C_FPU
	gen_load_base(HOST_R28, &fpu);
#endif
	cache_addd(PPC_BCTR);

	// epilog
	epilog_addr = ppc_addr32(cache.pos);
	for (i=0;i<6;i++) IMM_OP(58, HOST_R26+i, HOST_R1, PPC_FRAME_REGS+i*8); // ld
	IMM_OP(14, HOST_R1, HOST_R1, PPC_FRAME_SIZE);               // addi r1,r1,framesize
	IMM_OP(58, HOST_R0, HOST_R1, 16);                           // ld r0,16(r1)
	EXT_OP(HOST_R0, 8, 0, 467, 0);                              // mtlr r0
	cache_addd(PPC_BLR);

	// trampoline to call get_CF()
	getCF_glue = ppc_addr32(cache.pos);
	gen_jump_code(ppc_code32((void*)get_CF));
}

// return from a function
static void gen_return_function(void) {
	gen_jump_code(epilog_addr);
}

#ifdef DRC_FLAGS_INVALIDATION
// called when a call to a function can be replaced by a
// call to a simpler function
// The slot is four instructions long. Results may leave rubbish in the upper
// half of FC_RETOP, the parameters are clean.
static void gen_fill_function_ptr(const Bit8u * pos,void* fct_ptr,Bitu flags_type) {
	Bit32u *op = (Bit32u*)pos;
	Bit32u *end = op+4;

	switch (flags_type) {
#ifdef DRC_FLAGS_INVALIDATION_DCODE
		// try to avoid function calls but rather directly fill in code
		case t_ADDb:
		case t_ADDw:
		case t_ADDd:
			*op++ = PPC_EXT(FC_RETOP, FC_OP1, FC_OP2, 266, 0); // add
			break;
		case t_ORb:
		case t_ORw:
		case t_ORd:
			*op++ = PPC_EXT(FC_OP1, FC_RETOP, FC_OP2, 444, 0); // or
			break;
		case t_ADCb:
		case t_ADCw:
		case t_ADCd:
			op[0] = PPC_EXT(HOST_R26, FC_OP1, FC_OP2, 266, 0); // r26 = FC_OP1 + FC_OP2
			op[1] = 0x48000001 | ((getCF_glue-ppc_addr32(op+1)) & 0x03FFFFFC); // bl get_CF
			op[2] = PPC_IMM(12, HOST_R0, FC_RETOP, -1);        // addic r0,FC_RETOP,-1 (XER[CA] = !!CF)
			op[3] = PPC_EXT(FC_RETOP, HOST_R26, 0, 202, 0);    // addze; FC_RETOP = r26 + !!CF
			return;
		case t_SBBb:
		case t_SBBw:
		case t_SBBd:
			op[0] = PPC_EXT(HOST_R26, FC_OP2, FC_OP1, 40, 0);  // r26 = FC_OP1 - FC_OP2
			op[1] = 0x48000001 | ((getCF_glue-ppc_addr32(op+1)) & 0x03FFFFFC); // bl get_CF
			op[2] = PPC_IMM(8, HOST_R0, FC_RETOP, 0);          // subfic r0,FC_RETOP,0 (XER[CA] = !CF)
			op[3] = PPC_EXT(FC_RETOP, HOST_R26, 0, 234, 0);    // addme; FC_RETOP = r26 - 1 + !CF
			return;
		case t_ANDb:
		case t_ANDw:
		case t_ANDd:
			*op++ = PPC_EXT(FC_OP1, FC_RETOP, FC_OP2, 28, 0);  // and
			break;
		case t_SUBb:
		case t_SUBw:
		case t_SUBd:
			*op++ = PPC_EXT(FC_RETOP, FC_OP2, FC_OP1, 40, 0);  // subf (FC_OP1 - FC_OP2)
			break;
		case t_XORb:
		case t_XORw:
		case t_XORd:
			*op++ = PPC_EXT(FC_OP1, FC_RETOP, FC_OP2, 316, 0); // xor
			break;
		case t_CMPb:
		case t_CMPw:
		case t_CMPd:
		case t_TESTb:
		case t_TESTw:
		case t_TESTd:
			break;
		case t_INCb:
		case t_INCw:
		case t_INCd:
			*op++ = PPC_IMM(14, FC_RETOP, FC_OP1, 1);          // addi FC_RETOP,FC_OP1,1
			break;
		case t_DECb:
		case t_DECw:
		case t_DECd:
			*op++ = PPC_IMM(14, FC_RETOP, FC_OP1, -1);         // addi FC_RETOP,FC_OP1,-1
			break;
		case t_NEGb:
		case t_NEGw:
		case t_NEGd:
			*op++ = PPC_EXT(FC_RETOP, FC_OP1, 0, 104, 0);      // neg
			break;
		case t_SHLb:
		case t_SHLw:
		case t_SHLd:
			*op++ = PPC_EXT(FC_OP1, FC_RETOP, FC_OP2, 24, 0);  // slw
			break;
		case t_SHRb:
		case t_SHRw:
		case t_SHRd:
			*op++ = PPC_EXT(FC_OP1, FC_RETOP, FC_OP2, 536, 0); // srw
			break;
		case t_SARb:
			*op++ = PPC_EXT(FC_OP1, FC_OP1, 0, 954, 0);        // extsb
			*op++ = PPC_EXT(FC_OP1, FC_RETOP, FC_OP2, 792, 0); // sraw
			break;
		case t_SARw:
			*op++ = PPC_EXT(FC_OP1, FC_OP1, 0, 922, 0);        // extsh
			*op++ = PPC_EXT(FC_OP1, FC_RETOP, FC_OP2, 792, 0); // sraw
			break;
		case t_SARd:
			*op++ = PPC_EXT(FC_OP1, FC_RETOP, FC_OP2, 792, 0); // sraw
			break;

		case t_ROLb: // spread the byte over the register, then rotate
			*op++ = PPC_RLW(20, FC_OP1, FC_OP1, 8, 16, 23, 0);
			*op++ = PPC_RLW(20, FC_OP1, FC_OP1, 16, 0, 15, 0);
			*op++ = PPC_RLW(23, FC_OP1, FC_RETOP, FC_OP2, 0, 31, 0); // rotlw
			break;
		case t_ROLw:
			*op++ = PPC_RLW(20, FC_OP1, FC_OP1, 16, 0, 15, 0);
			*op++ = PPC_RLW(23, FC_OP1, FC_RETOP, FC_OP2, 0, 31, 0); // rotlw
			break;
		case t_ROLd:
			*op++ = PPC_RLW(23, FC_OP1, FC_RETOP, FC_OP2, 0, 31, 0); // rotlw
			break;

		case t_RORw:
			*op++ = PPC_RLW(20, FC_OP1, FC_OP1, 16, 0, 15, 0);
			// fallthrough
		case t_RORd:
			*op++ = PPC_IMM(8, FC_OP2, FC_OP2, 32);                  // subfic (32 - FC_OP2)
			*op++ = PPC_RLW(23, FC_OP1, FC_RETOP, FC_OP2, 0, 31, 0); // rotlw
			break;
#endif
		default:
			do_gen_call(fct_ptr, op, true);
			return;
	}

	if (op < end) *op = 0x48000000 + 4*(Bit32u)(end-op); // b end
}
#endif

// mov 16bit value from Segs[index] into dest_reg using FC_SEGS_ADDR (index modulo 2 must be zero)
// 16bit moves may destroy the upper 16bit of the destination register
static void gen_mov_seg16_to_reg(HostReg dest_reg,Bitu index) {
	IMM_OP(40, dest_reg, FC_SEGS_ADDR, index); // lhz
}

// mov 32bit value from Segs[index] into dest_reg using FC_SEGS_ADDR (index modulo 4 must be zero)
static void gen_mov_seg32_to_reg(HostReg dest_reg,Bitu index) {
	IMM_OP(32, dest_reg, FC_SEGS_ADDR, index); // lwz
}

// add a 32bit value from Segs[index] to a full register using FC_SEGS_ADDR (index modulo 4 must be zero)
static void gen_add_seg32_to_reg(HostReg reg,Bitu index) {
	IMM_OP(32, HOST_R8, FC_SEGS_ADDR, index);  // lwz
	EXT_OP(reg, reg, HOST_R8, 266, 0);         // add
	gen_clean_param(reg);
}

// mov 16bit value from cpu_regs[index] into dest_reg using FC_REGS_ADDR (index modulo 2 must be zero)
// 16bit moves may destroy the upper 16bit of the destination register
static void gen_mov_regval16_to_reg(HostReg dest_reg,Bitu index) {
	IMM_OP(40, dest_reg, FC_REGS_ADDR, index); // lhz
}

// mov 32bit value from cpu_regs[index] into dest_reg using FC_REGS_ADDR (index modulo 4 must be zero)
static void gen_mov_regval32_to_reg(HostReg dest_reg,Bitu index) {
	IMM_OP(32, dest_reg, FC_REGS_ADDR, index); // lwz
}

// move an 8bit value from cpu_regs[index] into dest_reg using FC_REGS_ADDR
// the upper 24bit of the destination register can be destroyed
static void gen_mov_regbyte_to_reg_low(HostReg dest_reg,Bitu index) {
	IMM_OP(34, dest_reg, FC_REGS_ADDR, index); // lbz
}
static void INLINE gen_mov_regbyte_to_reg_low_canuseword(HostReg dest_reg,Bitu index) {
	IMM_OP(34, dest_reg, FC_REGS_ADDR, index); // lbz
}

// add a 32bit value from cpu_regs[index] to a full register using FC_REGS_ADDR (index modulo 4 must be zero)
static void gen_add_regval32_to_reg(HostReg reg,Bitu index) {
	IMM_OP(32, HOST_R8, FC_REGS_ADDR, index);  // lwz
	EXT_OP(reg, reg, HOST_R8, 266, 0);         // add
	gen_clean_param(reg);
}

// move 16bit of register into cpu_regs[index] using FC_REGS_ADDR (index modulo 2 must be zero)
static void gen_mov_regval16_from_reg(HostReg src_reg,Bitu index) {
	IMM_OP(44, src_reg, FC_REGS_ADDR, index);  // sth
}

// move 32bit of register into cpu_regs[index] using FC_REGS_ADDR (index modulo 4 must be zero)
static void gen_mov_regval32_from_reg(HostReg src_reg,Bitu index) {
	IMM_OP(36, src_reg, FC_REGS_ADDR, index);  // stw
}

// move the lowest 8bit of a register into cpu_regs[index] using FC_REGS_ADDR
static void gen_mov_regbyte_from_reg_low(HostReg src_reg,Bitu index) {
	IMM_OP(38, src_reg, FC_REGS_ADDR, index);  // stb
}

// move 32bit (dword==true) or 16bit (dword==false) of a register into cpu_regs[index] using FC_REGS_ADDR
static void gen_mov_regword_from_reg(HostReg src_reg,Bitu index,bool dword) {
	if (dword) gen_mov_regval32_from_reg(src_reg, index);
	else gen_mov_regval16_from_reg(src_reg, index);
}

// move a 32bit (dword==true) or 16bit (dword==false) value from cpu_regs[index] into dest_reg using FC_REGS_ADDR
// 16bit moves may destroy the upper 16bit of the destination register
static void gen_mov_regword_to_reg(HostReg dest_reg,Bitu index,bool dword) {
	if (dword) gen_mov_regval32_to_reg(dest_reg, index);
	else gen_mov_regval16_to_reg(dest_reg, index);
}
