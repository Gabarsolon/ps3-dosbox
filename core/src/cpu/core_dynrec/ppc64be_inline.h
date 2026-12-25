/*
	Parts of the PowerPC backend that need the decoder's types and helper
	functions: memory and stack accesses without a call, fused compare and
	jump, and the block lookup for return instructions.
*/

// functions that do not touch the emulated registers, eip and CPU_Cycles
static int dynrec_keeps(void* func) {
	static void* const reads_flags[] = {
		(void*)&dynrec_get_of,(void*)&dynrec_get_nof,(void*)&dynrec_get_cf,(void*)&dynrec_get_ncf,(void*)&dynrec_get_zf,
		(void*)&dynrec_get_nzf,(void*)&dynrec_get_sf,(void*)&dynrec_get_nsf,(void*)&dynrec_get_pf,(void*)&dynrec_get_npf,
		(void*)&dynrec_get_cf_or_zf,(void*)&dynrec_get_ncf_and_nzf,(void*)&dynrec_get_sf_neq_of,(void*)&dynrec_get_sf_eq_of,
		(void*)&dynrec_get_zf_or_sf_neq_of,(void*)&dynrec_get_nzf_and_sf_eq_of,
	};
	static void* const changes_flags[] = {
		(void*)&dynrec_add_byte,(void*)&dynrec_add_byte_simple,(void*)&dynrec_adc_byte,(void*)&dynrec_adc_byte_simple,
		(void*)&dynrec_sub_byte,(void*)&dynrec_sub_byte_simple,(void*)&dynrec_sbb_byte,(void*)&dynrec_sbb_byte_simple,
		(void*)&dynrec_cmp_byte,(void*)&dynrec_cmp_byte_simple,(void*)&dynrec_xor_byte,(void*)&dynrec_xor_byte_simple,
		(void*)&dynrec_and_byte,(void*)&dynrec_and_byte_simple,(void*)&dynrec_or_byte,(void*)&dynrec_or_byte_simple,
		(void*)&dynrec_test_byte,(void*)&dynrec_test_byte_simple,(void*)&dynrec_add_word,(void*)&dynrec_add_word_simple,
		(void*)&dynrec_adc_word,(void*)&dynrec_adc_word_simple,(void*)&dynrec_sub_word,(void*)&dynrec_sub_word_simple,
		(void*)&dynrec_sbb_word,(void*)&dynrec_sbb_word_simple,(void*)&dynrec_cmp_word,(void*)&dynrec_cmp_word_simple,
		(void*)&dynrec_xor_word,(void*)&dynrec_xor_word_simple,(void*)&dynrec_and_word,(void*)&dynrec_and_word_simple,
		(void*)&dynrec_or_word,(void*)&dynrec_or_word_simple,(void*)&dynrec_test_word,(void*)&dynrec_test_word_simple,
		(void*)&dynrec_add_dword,(void*)&dynrec_add_dword_simple,(void*)&dynrec_adc_dword,(void*)&dynrec_adc_dword_simple,
		(void*)&dynrec_sub_dword,(void*)&dynrec_sub_dword_simple,(void*)&dynrec_sbb_dword,(void*)&dynrec_sbb_dword_simple,
		(void*)&dynrec_cmp_dword,(void*)&dynrec_cmp_dword_simple,(void*)&dynrec_xor_dword,(void*)&dynrec_xor_dword_simple,
		(void*)&dynrec_and_dword,(void*)&dynrec_and_dword_simple,(void*)&dynrec_or_dword,(void*)&dynrec_or_dword_simple,
		(void*)&dynrec_test_dword,(void*)&dynrec_test_dword_simple,(void*)&dynrec_inc_byte,(void*)&dynrec_inc_byte_simple,
		(void*)&dynrec_dec_byte,(void*)&dynrec_dec_byte_simple,(void*)&dynrec_not_byte,(void*)&dynrec_neg_byte,
		(void*)&dynrec_neg_byte_simple,(void*)&dynrec_inc_word,(void*)&dynrec_inc_word_simple,(void*)&dynrec_dec_word,
		(void*)&dynrec_dec_word_simple,(void*)&dynrec_not_word,(void*)&dynrec_neg_word,(void*)&dynrec_neg_word_simple,
		(void*)&dynrec_inc_dword,(void*)&dynrec_inc_dword_simple,(void*)&dynrec_dec_dword,(void*)&dynrec_dec_dword_simple,
		(void*)&dynrec_not_dword,(void*)&dynrec_neg_dword,(void*)&dynrec_neg_dword_simple,(void*)&dynrec_rol_byte,
		(void*)&dynrec_rol_byte_simple,(void*)&dynrec_ror_byte,(void*)&dynrec_ror_byte_simple,(void*)&dynrec_rcl_byte,
		(void*)&dynrec_rcr_byte,(void*)&dynrec_shl_byte,(void*)&dynrec_shl_byte_simple,(void*)&dynrec_shr_byte,
		(void*)&dynrec_shr_byte_simple,(void*)&dynrec_sar_byte,(void*)&dynrec_sar_byte_simple,(void*)&dynrec_rol_word,
		(void*)&dynrec_rol_word_simple,(void*)&dynrec_ror_word,(void*)&dynrec_ror_word_simple,(void*)&dynrec_rcl_word,
		(void*)&dynrec_rcr_word,(void*)&dynrec_shl_word,(void*)&dynrec_shl_word_simple,(void*)&dynrec_shr_word,
		(void*)&dynrec_shr_word_simple,(void*)&dynrec_sar_word,(void*)&dynrec_sar_word_simple,(void*)&dynrec_rol_dword,
		(void*)&dynrec_rol_dword_simple,(void*)&dynrec_ror_dword,(void*)&dynrec_ror_dword_simple,(void*)&dynrec_rcl_dword,
		(void*)&dynrec_rcr_dword,(void*)&dynrec_shl_dword,(void*)&dynrec_shl_dword_simple,(void*)&dynrec_shr_dword,
		(void*)&dynrec_shr_dword_simple,(void*)&dynrec_sar_dword,(void*)&dynrec_sar_dword_simple,(void*)&dynrec_dshl_word,
		(void*)&dynrec_dshl_word_simple,(void*)&dynrec_dshl_dword,(void*)&dynrec_dshl_dword_simple,(void*)&dynrec_dshr_word,
		(void*)&dynrec_dshr_word_simple,(void*)&dynrec_dshr_dword,(void*)&dynrec_dshr_dword_simple,
		(void*)&dynrec_dimul_word,(void*)&dynrec_dimul_dword,(void*)&dynrec_cbw,(void*)&dynrec_cwde,(void*)&dynrec_cwd,
		(void*)&dynrec_cdq,(void*)&dynrec_sahf,(void*)&dynrec_cmc,(void*)&dynrec_clc,(void*)&dynrec_stc,(void*)&dynrec_cld,
		(void*)&dynrec_std,
	};
	for (void* f : reads_flags) if (f==func) return KEEPS_REGS_FLAGS;
	for (void* f : changes_flags) if (f==func) return KEEPS_REGS;
	return KEEPS_NOTHING;
}

/*
	The block is translated for a flat 32-bit program: DS, SS and the stack pointer
	can reach all memory and start at the same address. An instruction that loads DS
	or SS ends such a block, and nobody else jumps into it.

	Most DOS extenders start at 0 without paging. Programs made with DJGPP (Quake)
	have another base, and their DPMI host turns paging on. Then dyn_linear is false
	and each access goes through the TLB. An access to a page that is not there runs
	the handler of the DPMI host inside the C function, like the interpreter does, see
	dynrec_paged_read(). So the registers need not be exact there either.
*/
static bool dyn_flat;
static bool dyn_linear;	// most reads are from memory above 1 MB
static Bit32u dyn_base;	// of DS and SS, if dyn_flat
static bool dyn_paged_off;	// the handler of page faults does more than that

static bool dyn_is_flat(void) {
	return cpu.code.big && SegPhys(ds)==SegPhys(ss) && cpu.stack.mask==0xFFFFFFFF && (mem_linear_limit || !dyn_paged_off);
}

// can the block run now?
static bool dyn_fits(const CacheBlockDynRec * block) {
	return !block->flat || (dyn_is_flat() && block->base==SegPhys(ds) && block->linear==(mem_linear_limit!=0));
}

// the table is only for one set of segments
static void next_blocks_select(void) {
	static Bit32u code = 0,data = 0;
	if (GCC_LIKELY(code==SegPhys(cs) && data==SegPhys(ds))) return;
	code = SegPhys(cs);
	data = SegPhys(ds);
	next_blocks_clear();
}

/*
	Rare cases of memory accesses in flat blocks with paging. If the page is not there,
	this runs the program's (that is, the DPMI host's) handler until it comes back to
	the same place. It keeps the registers of the program, so it does not matter that
	most of cpu_regs is old now. Only the stack pointer has to be below everything that
	is in use, in case the handler runs on the same stack.
*/
struct PagedAccess {
	Bit32u esp;
	double start;
	bool fault;
	PagedAccess(PhysPt addr,Bitu size,Bit32u now,bool write) {
		const auto missing = [write](PhysPt a) {
			return ((write ? get_tlb_writehandler(a) : get_tlb_readhandler(a))->flags & PFLAG_INIT)!=0;
		};
		fault = paging.enabled && (missing(addr) || missing(addr+(PhysPt)size-1));
		if (!fault) return;
		esp = reg_esp;
		if (now) reg_esp = now;
		reg_esp -= 0x200;
		start = PIC_FullIndex();
	}
	~PagedAccess() {
		if (!fault) return;
		reg_esp = esp;
		// this handler has switched to something else
		if (PIC_FullIndex()-start>200) dyn_paged_off = true;
	}
};

static Bit32u dynrec_paged_read(PhysPt addr,Bit32u esp,Bitu size) {
	PagedAccess access(addr,size,esp,false);
	return size==4 ? mem_readd(addr) : size==2 ? mem_readw(addr) : mem_readb(addr);
}

// true: the write is not done, it would change the running block
static bool dynrec_paged_write(PhysPt addr,Bit32u val,Bit32u esp,Bitu size) {
	if ((addr&4095)+size>4096) {
		// over the end of a page: each byte can hit the running block
		for (Bitu i=0;i<size;i++) if (dynrec_paged_write(addr+(PhysPt)i,val>>(8*i) & 0xFF,esp,1)) return true;
		return false;
	}
	PagedAccess access(addr,size,esp,true);
	if (!get_tlb_write(addr) && (get_tlb_writehandler(addr)->flags & (PFLAG_HASCODE16|PFLAG_HASCODE32))) {
		return size==4 ? mem_writed_checked_drc(addr,val) : size==2 ? mem_writew_checked_drc(addr,(Bit16u)val) : mem_writeb_checked_drc(addr,(Bit8u)val);
	}
	if (!get_tlb_write(addr)) return PAGING_InitAndWrite(addr,val,size);
	if (size==4) mem_writed(addr,val);
	else if (size==2) mem_writew(addr,(Bit16u)val);
	else mem_writeb(addr,(Bit8u)val);
	return false;
}

/*
	The same from a scheduled block. It cannot stop here if it changes its own code,
	because its registers are not exact. So it goes on to its end with the old code,
	and from then on blocks that start there are not scheduled.
*/
static Bit8u dyn_exact[4096];
static bool dynrec_scheduled_write(PhysPt addr,Bit32u val,Bit32u esp,Bitu size) {
	if (GCC_LIKELY(!dynrec_paged_write(addr,val,esp,size))) return false;
	dyn_exact[(SegPhys(cs)+reg_eip)&4095] = 1;
	// (each try has removed the blocks in the way)
	while (dynrec_paged_write(addr,val,esp,size)) {}
	cpu.exception.which = 0;
	return false;
}

#include "ppc64be_fpstate.h"

/*
	Memory access: look up the page in the TLB and access host memory. The rare
	cases (page without host memory, access across a page border) are handled
	by the C functions, called from code at the end of the block.
*/
enum SlowKind { SLOW_NONE, SLOW_READ, SLOW_WRITE, SLOW_PUSH, SLOW_POP, SLOW_PUSHA, SLOW_POPA, SLOW_LINEAR,
	SLOW_FPGUARD, SLOW_FPEXIT };	// see ppc64be_x87.h
struct SlowPath {
	SlowKind kind;
	const Bit8u* branches[2];
	const Bit8u* back;
	HostReg addr,val;
	Bitu size;
	Bitu eip_change,cycles;
	Bit32u valid,dirty;	// at the branches
	// after the scheduler (ppc64be_sched.h)
	bool moved;			// addr of a SLOW_LINEAR is 1 MB less
	bool is_number;		// the address is number, not in a register
	Bit32u number;
	Bit32u save,save_cr;	// registers that the rare case has to keep
	FpState fp;			// before the instruction
};
static SlowPath slow_paths[129];
static Bitu slow_paths_used = 0;
static Bit8u save_info_fp[512];	// number of the slow path + 1

// an exit in the middle of the block, the x87 registers are as before that instruction
static void fp_store_exit(Bitu info) {
	if (save_info_fp[info]) fp_store(slow_paths[save_info_fp[info]-1].fp);
	save_info_fp[info] = 0;
}

// r9 = host address of the guest address in reg; clobbers r0
static void gen_host_address(HostReg reg,Bitu size,bool write) {
	const Bit32u table = write ? ppc_addr32(&paging.tlb.write[0]) : ppc_addr32(&paging.tlb.read[0]);
	const Bitu shift = sizeof(HostPt)==8 ? 3 : 2;
	auto& slow = slow_paths[slow_paths_used];
	slow.branches[0] = slow.branches[1] = 0;
	slow.valid = mir_valid;
	slow.dirty = mir_dirty;
	if (size>1) RLW_OP(21, reg, HOST_R0, 0, 20, 31, 0);                 // clrlwi r0,reg,20
	RLW_OP(21, reg, HOST_R9, 20+shift, 12-shift, 31-shift, 0);          // r9 = (reg>>12)*sizeof(HostPt)
	IMM_OP(15, HOST_R9, HOST_R9, (table+0x8000u)>>16);                  // addis r9,r9,table@ha
	if (size>1) IMM_OP(10, 6<<2, HOST_R0, 4096-size);                   // cmplwi cr6,r0,4096-size
	IMM_OP(sizeof(HostPt)==8 ? 58 : 32, HOST_R9, HOST_R9, table);       // ld/lwz r9,table@l(r9)
	if (size>1) {
		slow.branches[0] = cache.pos;
		IMM_OP(16, 14, 6*4+1, 0);                                       // bgt- cr6,slow
	}
	IMM_OP(11, sizeof(HostPt)==8 ? 1 : 0, HOST_R9, 0);                  // cmpdi/cmpwi r9,0
	slow.branches[1] = cache.pos;
	IMM_OP(16, 14, 2, 0);                                               // beq- slow
	if (sizeof(HostPt)==8) gen_clean_reg(reg);
	EXT_OP(HOST_R9, HOST_R9, reg, 266, 0);                              // add r9,r9,reg
	if (sizeof(HostPt)==4) gen_clean_reg(HOST_R9);
}

static void gen_guest_load(HostReg dst,Bitu size) {
	if (size==1) IMM_OP(34, dst, HOST_R9, 0);                           // lbz
	else EXT_OP(dst, 0, HOST_R9, size==4 ? 534 : 790, 0);               // lwbrx/lhbrx
}

static void gen_guest_store(HostReg val,Bitu size) {
	if (size==1) IMM_OP(38, val, HOST_R9, 0);                           // stb
	else EXT_OP(val, 0, HOST_R9, size==4 ? 662 : 918, 0);               // stwbrx/sthbrx
}

static void slow_path_done(SlowKind kind,HostReg addr,HostReg val,Bitu size) {
	auto& slow = slow_paths[slow_paths_used++];
	if (!decode.cycles) decode.cycles++;
	slow.kind = kind;
	slow.moved = slow.is_number = false;
	slow.save = slow.save_cr = 0;
	slow.addr = addr;
	slow.val = val;
	slow.size = size;
	slow.back = cache.pos;
	slow.eip_change = decode.op_start-decode.code_start;
	slow.cycles = decode.cycles;
	slow.fp = fp;
}

static void dyn_linear_read(HostReg addr,HostReg dst,Bitu size,bool clean);
static bool dyn_inline_read(HostReg reg_addr,HostReg reg_dst,Bitu size) {
	if (slow_paths_used>=128) return false;
	if (reg_addr<=HOST_R10 && reg_addr!=HOST_R9) { } else if (reg_addr!=FC_ADDR) return false;
	dyn_linear_read(reg_addr, reg_dst, size, false);
	return true;
}

static bool dyn_inline_write(HostReg reg_addr,HostReg reg_val,Bitu size) {
	if (slow_paths_used>=128 || reg_addr==FC_OP2) return false;
	gen_host_address(reg_addr, size, true);
	gen_guest_store(reg_val, size);
	slow_path_done(SLOW_WRITE, reg_addr, reg_val, size);
	return true;
}

// Read plain memory above 1 MB without the TLB; everything else (this includes
// the other memory below 1 MB) goes the normal way at the end of the block.
// clean: the upper half of the address is normally 0
static void dyn_linear_read(HostReg addr,HostReg dst,Bitu size,bool clean) {
	if (!dyn_linear) {
		if (slow_paths_used>=128) E_Exit("DYNREC: too many memory accesses");
		gen_host_address(addr, size, false);
		gen_guest_load(dst, size);
		slow_path_done(SLOW_READ, addr, dst, size);
		return;
	}
	const HostReg limit = mir_use(MIR_LIMIT);
	auto& slow = slow_paths[slow_paths_used];
	slow.valid = mir_valid;
	slow.dirty = mir_dirty;
	slow.branches[1] = 0;
	IMM_OP(15, HOST_R9, addr, -16);                                     // addis r9,addr,-16
	EXT_OP(clean ? 1 : 0, HOST_R9, limit, 32, 0);                       // cmpld/cmplw r9,limit
	slow.branches[0] = cache.pos;
	IMM_OP(16, 6, 0, 0);                                                // bge- slow
	if (!clean) gen_clean_reg(HOST_R9);
	EXT_OP(dst, HOST_R27, HOST_R9, size==4 ? 534 : size==2 ? 790 : 87, 0); // lwbrx/lhbrx/lbzx
	slow_path_done(SLOW_LINEAR, addr, dst, size);
}

// the linear address reg+offset of the stack or data segment, in reg itself or in tmp
static HostReg gen_flat_address(HostReg tmp,HostReg reg,Bit32u offset) {
	offset += dyn_base;
	if (!offset) return reg;
	const Bit32u low = (Bit32u)(Bit32s)(Bit16s)offset;
	if (offset!=low) {
		IMM_OP(15, tmp, reg, (offset-low)>>16);                         // addis
		reg = tmp;
	}
	if (low) IMM_OP(14, tmp, reg, low);                                 // addi
	return tmp;
}

// r10 = new stack offset within the stack mask, r11 = mask
// push: value in FC_OP1; pop: value to FC_RETOP
static void gen_stack_access(bool push,Bitu size) {
	if (dyn_flat) {
		const HostReg esp = mir_use(DRC_REG_ESP);
		if (push) dyn_inline_write(gen_flat_address(HOST_R7, esp, 0u-(Bit32u)size), FC_OP1, size);
		else dyn_linear_read(gen_flat_address(HOST_R7, esp, 0), FC_RETOP, size, !dyn_base);
		IMM_OP(14, esp, esp, push ? 0u-(Bit32u)size : size);            // addi esp,esp,+-size
		mir_written(DRC_REG_ESP);
		return;
	}
	if (slow_paths_used>=128) {
		void* func = push ? (size==4 ? (void*)&dynrec_push_dword : (void*)&dynrec_push_word) :
			(size==4 ? (void*)&dynrec_pop_dword : (void*)&dynrec_pop_word);
		gen_call_function_raw(func);
		return;
	}
	mir_load_all();	// the state after the rare case: everything is loaded again
	const HostReg esp = HOST_MIR(DRC_REG_ESP);
	Bit32s mask = (Bit32s)ppc_addr32(&cpu.stack.mask) + (Bit32s)sizeof(cpu.stack.mask)-4;
	HostReg ld = gen_addr(mask, 11);
	IMM_OP(32, 11, ld, mask);                                           // lwz r11,mask
	IMM_OP(14, HOST_R10, esp, push ? 0u-(Bit32u)size : size);           // addi r10,esp,+-size
	EXT_OP(HOST_R10, HOST_R10, 11, 28, 0);                              // and r10,r10,r11
	if (push) gen_mov_regs(HOST_R7, HOST_R10);
	else EXT_OP(esp, HOST_R7, 11, 28, 0);                               // and r7,esp,r11
	gen_add_seg32_to_reg(HOST_R7, (Bitu)DRCD_SEG_PHYS(DRC_SEG_SS)-(Bitu)&Segs);
	gen_host_address(HOST_R7, size, push);
	if (push) gen_guest_store(FC_OP1, size);
	else gen_guest_load(FC_RETOP, size);
	EXT_OP(esp, HOST_R0, 11, 60, 0);                                    // andc r0,esp,r11
	EXT_OP(HOST_R0, HOST_R10, HOST_R10, 444, 0);                        // or r10,r0,r10
	gen_mov_word_from_reg(HOST_R10, &reg_esp, true);
	slow_path_done(push ? SLOW_PUSH : SLOW_POP, HOST_R7, FC_OP1, size);
}
static void dyn_call_push_word(void) { gen_stack_access(true, 2); }
static void dyn_call_push_dword(void) { gen_stack_access(true, 4); }
static void dyn_call_pop_word(void) { gen_stack_access(false, 2); }
static void dyn_call_pop_dword(void) { gen_stack_access(false, 4); }

static void gen_call_code(void* func) {
	cache.pos += do_gen_call(func, (Bit32u*)cache.pos, false);
}

// keep registers over the call for a rare case
static void slow_path_save(Bit32u regs,Bit32u crs,bool restore) {
	Bitu slot = PPC_FRAME_SAVE;
	if (crs) {
		Bit32u mask = 0;
		for (Bitu c=0;c<8;c++) if (crs>>c & 1) mask |= 0x80>>c;
		if (restore) {
			IMM_OP(32, HOST_R0, HOST_R1, slot);                         // lwz r0
			cache_addd(0x7C000120 | mask<<12);                          // mtcrf mask,r0
		} else {
			cache_addd(0x7C000026);                                     // mfcr r0
			IMM_OP(36, HOST_R0, HOST_R1, slot);                         // stw r0
		}
	}
	for (Bitu r=3;r<=12;r++) if (regs>>r & 1) IMM_OP(restore ? 58 : 62, r, HOST_R1, slot+(r-2)*8); // ld/std
}

// Rare cases of x87 instructions. The registers are exact at these places.
static void fp_slow_path(SlowPath& slow) {
	Bitu cycles = slow.cycles-1;
	const Bit8u* back = 0;
	if (slow.kind==SLOW_FPGUARD) {
		gen_mov_dword_to_reg_imm(FC_OP1, slow.number);
		gen_mov_dword_to_reg_imm(FC_OP2, block_ptr);
		gen_mov_dword_to_reg_imm(FC_OP3, (Bit32u)(decode.code_start+slow.eip_change));
		gen_call_code((void*)&dynrec_fpu_guard);
		IMM_OP(11, 0, FC_RETOP, 0);                                     // cmpwi r3,0
		back = cache.pos;
		IMM_OP(16, 4, 2, 8);                                            // bne over the next one
		gen_jump_code(ppc_addr32(slow.back));
	} else {
		fp_store(slow.fp);
		cycles = slow.cycles;
	}
	gen_add_direct_word(&reg_eip, slow.eip_change, true);
	gen_sub_direct_word(&CPU_Cycles, cycles, true);
	dyn_return(slow.kind==SLOW_FPGUARD ? BR_Normal : BR_Opcode);
}

static void dyn_schedule(void);
static void fp_finish_guard(void);
static void dyn_fill_slow_paths(void) {
	fp_finish_guard();
	dyn_schedule();
#ifdef DRC_BLOCK_LOG
	drc_hot_end=cache.pos;
#endif
	for (Bitu i=0; i<slow_paths_used; i++) {
		auto& slow = slow_paths[i];
		if (slow.kind==SLOW_NONE) continue;
		for (const Bit8u* b : slow.branches) if (b) {
			const Bits len = cache.pos-b;
			if (len>=0x8000) E_Exit("DYNREC: branch out of range");
			((Bit16u*)b)[1] = (Bit16u)len;
		}
		mir_start(slow.valid, slow.dirty);
		if (slow.kind>=SLOW_FPGUARD) {
			fp_slow_path(slow);
			continue;
		}
		if (slow.kind==SLOW_LINEAR) {
			if (slow.moved) {
				IMM_OP(15, FC_OP2, slow.addr, 16);                      // addis r4,addr,16
				slow.addr = FC_OP2;
			}
			// the same with the TLB; if that is not possible either, call the function
			gen_host_address(slow.addr, slow.size, false);
			gen_guest_load(slow.val, slow.size);
			gen_jump_code(ppc_addr32(slow.back));
			for (const Bit8u* b : slow_paths[slow_paths_used].branches) if (b) ((Bit16u*)b)[1] = (Bit16u)(cache.pos-b);
			slow.kind = SLOW_READ;
		}
		const bool all = slow.kind>=SLOW_PUSH && slow.kind<=SLOW_POPA;
		if (slow.moved) {
			slow_path_save(slow.save, slow.save_cr, false);
			if (slow.kind==SLOW_WRITE) {
				// first, the code below changes r8
				gen_mov_regs(FC_OP2, slow.val);
				slow.val = FC_OP2;
				if (slow.is_number) gen_mov_dword_to_reg_imm(FC_OP1, slow.number);
				else gen_load_param_reg(slow.addr, 0);
				slow.addr = FC_OP1;
			}
			if (slow.kind==SLOW_READ && slow.is_number) {
				gen_mov_dword_to_reg_imm(FC_OP1, slow.number);
				slow.addr = FC_OP1;
			}
		}
		// a write into code compares its address with the running block, found by reg_eip
		mir_store(mir_dirty & (all ? MIR_MEMORY : slow.kind==SLOW_WRITE ? 1u<<MIR_CYCLES | 1u<<MIR_EIP : 1u<<MIR_CYCLES));
		if (all) {
			gen_call_stub(flags_store_addr);
			// these may run a page fault handler: load all registers again
			const bool dword = slow.size==4;
			if (slow.kind==SLOW_PUSH) {
				if (!dword) gen_extend_word(false, FC_OP1);
				gen_call_code(dword ? (void*)&dynrec_push_dword : (void*)&dynrec_push_word);
			} else if (slow.kind==SLOW_POP) gen_call_code(dword ? (void*)&dynrec_pop_dword : (void*)&dynrec_pop_word);
			else gen_call_code(slow.kind==SLOW_PUSHA ? (void*)&dynrec_pusha_dword : (void*)&dynrec_popa_dword);
			cache_addd(0x48000001 | ((mir_reload_addr-ppc_addr32(cache.pos)) & 0x03FFFFFC)); // bl reload
		} else {
			const bool read = slow.kind==SLOW_READ;
			const bool paged = dyn_flat && (!dyn_linear || (slow.moved && !read));
			void* func;
			if (paged) {
				func = read ? (void*)&dynrec_paged_read : slow.moved ? (void*)&dynrec_scheduled_write : (void*)&dynrec_paged_write;
				if (!read) {
					gen_mov_regs(FC_OP2, slow.val);
					if (slow.size==2) gen_extend_word(false, FC_OP2);
					if (slow.size==1) gen_extend_byte(false, FC_OP2);
				}
			} else if (read) func = slow.size==4 ? (void*)&mem_readd_checked_drc :
				slow.size==2 ? (void*)&mem_readw_checked_drc : (void*)&mem_readb_checked_drc;
			else {
				func = slow.size==4 ? (void*)&mem_writed_checked_drc :
					slow.size==2 ? (void*)&mem_writew_checked_drc : (void*)&mem_writeb_checked_drc;
				gen_mov_regs(FC_OP2, slow.val);
				if (slow.size==2) gen_extend_word(false, FC_OP2);
				if (slow.size==1) gen_extend_byte(false, FC_OP2);
			}
			gen_load_param_reg(slow.addr, 0);
			if (paged) {
				const Bitu param = read ? 1 : 2;
				if (slow.valid>>DRC_REG_ESP & 1) gen_load_param_reg(HOST_MIR(DRC_REG_ESP), param);
				else gen_load_param_imm(0, param);
				gen_load_param_imm(slow.size, param+1);
			}
			gen_call_code(func);
			mir_dirty &= ~(1u<<MIR_CYCLES);
			if (paged && read) {
				mir_load(MIR_CYCLES);
				gen_mov_regs(slow.val, FC_RETOP);
				if (slow.moved) slow_path_save(slow.save, slow.save_cr, true);
				gen_jump_code(ppc_addr32(slow.back));
				mir_unreachable();
				continue;
			}
			save_info_dynrec[used_save_info_dynrec].branch_pos = gen_create_branch_long_nonzero(FC_RETOP, false);
			save_info_dynrec[used_save_info_dynrec].cycles = slow.cycles;
			save_info_dynrec[used_save_info_dynrec].eip_change = slow.eip_change;
			if (!cpu.code.big) save_info_dynrec[used_save_info_dynrec].eip_change &= 0xffff;
			save_info_dynrec[used_save_info_dynrec].type = db_exception;
			save_info_fp[used_save_info_dynrec] = (Bit8u)(i+1);
			used_save_info_dynrec++;
			mir_load(MIR_CYCLES); // video memory takes cycles
			if (read) {
				if (slow.size==1) gen_mov_byte_to_reg_low(slow.val, &core_dynrec.readdata);
				else gen_mov_word_to_reg(slow.val, &core_dynrec.readdata, slow.size==4);
			}
			if (slow.moved) slow_path_save(slow.save, slow.save_cr, true);
		}
		gen_jump_code(ppc_addr32(slow.back));
		mir_unreachable();
	}
	slow_paths_used = 0;
	gen_link_stubs();
}

/*
	Conditional jump directly behind an instruction that sets the flags:
	compare the operands instead of evaluating the lazy flags.
*/
static bool gen_fused_compare(BranchTypes btype,Bitu &bo,Bitu &bi) {
	enum { LT, GT, EQ };
	const int kind = fuse.kind;
	const Bitu size = fuse.size;
	if (kind==FUSE_NONE) return false;
	const bool negated = btype & 1;
	bool has_unsigned = false;
	switch (btype & ~1) {
	case BR_Z: bi = EQ; break;
	case BR_S: bi = LT; break;
	case BR_B: bi = LT; has_unsigned = true; break;
	case BR_BE: bi = GT; has_unsigned = true; break;
	case BR_L: bi = LT; break;
	case BR_LE: bi = GT; break;
	default: return false;
	}
	const bool order = (btype & ~1)==BR_L || (btype & ~1)==BR_LE;
	bo = negated ? 4 : 12;
	if (bi==GT) bo = negated ? 12 : 4;	// "less or equal" is "not greater"

	HostReg a = kind==FUSE_INCDEC ? HOST_R26 : HOST_R24, b = HOST_R25;
	if (kind==FUSE_SUB && (btype & ~1)==BR_S) {
		EXT_OP(FC_RETOP, HOST_R25, HOST_R24, 40, 0);                    // subf r3,r25,r24
		a = FC_RETOP;
	} else if (kind==FUSE_SUB) {
		if (size!=4) {
			// move the values to the top of the registers
			RLW_OP(21, a, FC_OP1, 32-size*8, 0, size*8-1, 0);           // slwi
			RLW_OP(21, b, FC_OP2, 32-size*8, 0, size*8-1, 0);
			a = FC_OP1;
			b = FC_OP2;
		}
		EXT_OP(0, a, b, has_unsigned ? 32 : 0, 0);                      // cmplw/cmpw
		return true;
	} else if (kind==FUSE_ADD && (btype & ~1)==BR_B) {
		// carry: the result is smaller than an operand
		if (size!=4) {
			RLW_OP(21, a, FC_OP1, 32-size*8, 0, size*8-1, 0);
			RLW_OP(21, b, FC_OP2, 32-size*8, 0, size*8-1, 0);
			a = FC_OP1;
			b = FC_OP2;
		}
		EXT_OP(0, a, b, 32, 0);                                         // cmplw
		return true;
	} else if (kind==FUSE_LOGIC) {
		if ((btype & ~1)==BR_B) return false;
		if ((btype & ~1)==BR_BE) {	// no carry: zero is left
			bi = EQ;
			bo = negated ? 4 : 12;
		}
	} else if (order || has_unsigned) return false;	// needs overflow or carry

	// compare the result with zero
	if (size!=4) {
		RLW_OP(21, a, FC_OP1, 32-size*8, 0, size*8-1, 0);
		a = FC_OP1;
	}
	IMM_OP(11, 0, a, 0);                                                // cmpwi a,0
	return true;
}

static const Bit8u* dyn_fused_branch(BranchTypes btype) {
	Bitu bo,bi;
	if (!gen_fused_compare(btype, bo, bi)) return 0;
	IMM_OP(16, bo, bi, 0);
	return mir_note_branch(cache.pos-4);
}

// address of the code of the next block, 0 if the core has to look for it
static Bitu dynrec_next_block(Bit32u eip) {
	const PhysPt ip = SegPhys(cs)+eip;
	CodePageHandlerDynRec * handler = (CodePageHandlerDynRec *)get_tlb_readhandler(ip);
	if (!(handler->flags & (cpu.code.big ? PFLAG_HASCODE32 : PFLAG_HASCODE16))) return 0;
	CacheBlockDynRec * block = handler->FindCacheBlock(ip & 4095);
	if (!block || !dyn_fits(block)) return 0;
	if (block->flat) {
		next_blocks_select();
		// remember it for the code that dyn_return_indirect() makes
		auto& entry = next_blocks[eip%NEXT_BLOCKS];
		entry.eip = eip;
		entry.code = ppc_addr32(block->cache.start);
	}
	return (Bitu)block->cache.start;
}

static void dyn_return_indirect(void) {
	fp_flush();
	dyn_settle_flags();
	if (dyn_flat && mir_valid==MIR_ALL) {
		const HostReg eip = HOST_MIR(MIR_EIP);
		const Bit32u table = ppc_addr32(&next_blocks[0]);
		RLW_OP(21, eip, HOST_R9, 3, 31-3-(NEXT_BITS-1), 28, 0);         // r9 = eip%NEXT_BLOCKS*8
		IMM_OP(15, HOST_R9, HOST_R9, (table+0x8000u)>>16);              // addis r9,r9,table@ha
		IMM_OP(32, HOST_R0, HOST_R9, table);                            // lwz r0,table@l(r9)
		IMM_OP(32, HOST_R9, HOST_R9, table+4);                          // lwz r9,table+4@l(r9)
		EXT_OP(0, HOST_R0, eip, 32, 0);                                 // cmplw r0,eip
		const Bit8u* other = cache.pos;
		IMM_OP(16, 6, 2, 0);                                            // bne- other
		EXT_OP(HOST_R9, 9, 0, 467, 0);                                  // mtctr r9
		cache_addd(PPC_BCTR);
		((Bit16u*)other)[1] = (Bit16u)(cache.pos-other);
	}
	mir_read(FC_OP1, MIR_EIP, 0, 4);
	gen_call_code((void*)&dynrec_next_block);
	IMM_OP(11, 0, FC_RETOP, 0);                                         // cmpwi r3,0
	const Bit8u* none = cache.pos;
	IMM_OP(16, 14, 2, 0);                                               // beq- none
	EXT_OP(FC_RETOP, 9, 0, 467, 0);                                     // mtctr r3
	const Bit32u valid = mir_valid;
	mir_load_all();
	cache_addd(PPC_BCTR);
	mir_valid = valid;
	((Bit16u*)none)[1] = (Bit16u)(cache.pos-none);
	dyn_return(BR_Normal);
}

/*
	Flags at the end of a block. A loop often ends with flags that the next
	round overwrites before anything reads them. So look at the first
	instructions of both ways. This only looks at code inside the block and
	directly behind it (which then counts as part of the block): if that code
	changes, the block is translated again.
*/

// A byte that decides about the flags. The scanner does not look at addresses and
// other numbers, so these may be ones that the program changes.
static bool dyn_scan_changed;
static Bit8u dyn_scan_byte(PhysPt p) {
	const Bitu index = decode.page.index+(p-decode.code);
	if (decode.page.invmap && index<4096 && decode.page.invmap[index]) dyn_scan_changed = true;
	return mem_readb(p);
}

// Makes the next byte a part of the block. A number that changes does not end the block.
static void dyn_cover_byte(void) {
	if (decode.page.invmap && decode.page.index<4096 && decode.page.invmap[decode.page.index]) {
		decode_increase_wmapmask(1);
		decode.code++;
		decode.page.index++;
	} else decode_fetchb();
}

// Looks at the instructions from p to end; used: how many bytes decided it.
static FlagsNeeded dyn_scan_flags(PhysPt p,PhysPt end,Bitu &used) {
	const PhysPt start = p;
	FlagsNeeded needed = FLAGS_ALL;
	dyn_scan_changed = false;
	for (Bitu n=0;n<16;n++) {
		bool op32 = cpu.code.big, ad32 = cpu.code.big;
		Bit8u b;
		for (;;) {
			if (p>=end) goto done;
			b = dyn_scan_byte(p++);
			if (b==0x66) op32 = !cpu.code.big;
			else if (b==0x67) ad32 = !cpu.code.big;
			else if (b!=0x26 && b!=0x2E && b!=0x36 && b!=0x3E && b!=0x64 && b!=0x65) break;
		}
		bool modrm = false;
		Bitu imm = 0;
		Bit8u b2 = 0;
		if (b==0x0F) {
			if (p>=end) goto done;
			b2 = dyn_scan_byte(p++);
			if (b2==0xA4 || b2==0xAC || b2==0xBA) imm = 1; // double shifts can keep the flags, bit tests keep some
			else if (b2!=0xA5 && b2!=0xAD && b2!=0xA3 && b2!=0xAB && b2!=0xB3 && b2!=0xBB && b2!=0xB6 && b2!=0xB7 && b2!=0xBE && b2!=0xBF && b2!=0xAF) goto done;
			modrm = true;
		} else if (b<0x40) {
			if ((b&7)>5) goto done;
			needed = (b>>3)==2 || (b>>3)==3 ? FLAGS_CARRY : FLAGS_NONE;	// adc and sbb read the carry
			goto done;
		} else if (b<0x50) { // inc, dec
			needed = FLAGS_CARRY;
		} else if (b<0x60) { // push, pop
		} else switch (b) {
		case 0x60: case 0x61: break;
		case 0xF8: case 0xF9: case 0xFC: case 0xFD: break;
		case 0x68: imm = op32?4:2; break;
		case 0x6A: imm = 1; break;
		case 0x80: case 0x81: case 0x83: case 0xF6: case 0xF7: case 0xC0: case 0xC1:
		case 0xD0: case 0xD1: case 0xFE: case 0xFF: {
			if (p>=end) goto done;
			const Bitu reg = (dyn_scan_byte(p)>>3)&7;
			modrm = true;
			if (b<=0x83) {
				needed = reg==2 || reg==3 ? FLAGS_CARRY : FLAGS_NONE;
				p++;
				goto done;
			}
			if (b==0xF6 || b==0xF7) {
				if (reg==0 || reg==3) { needed = FLAGS_NONE; p++; goto done; } // test, neg
				if (reg==1) goto done;	// mul and div keep some flags
			} else if (b==0xD0 || b==0xD1) {
				if (reg>=4) { needed = FLAGS_NONE; p++; goto done; } // shl, shr, sar
				if (reg>=2) goto done;	// rol and ror keep some flags
			} else if (b==0xC0 || b==0xC1) {
				// shl, shr, sar of a register by a constant other than 0
				if (reg>=4 && (dyn_scan_byte(p)>>6)==3 && p+1<end && (dyn_scan_byte(p+1)&31)) { needed = FLAGS_NONE; p += 2; goto done; }
				if (reg==2 || reg==3) goto done;
				imm = 1;
			} else if (b==0xFE || b==0xFF) {
				if (reg<=1) needed = FLAGS_CARRY;
				else if (b!=0xFF || reg!=6) goto done;
			} else goto done;
			break;
		}
		case 0x84: case 0x85: case 0xA8: case 0xA9: // test
			needed = FLAGS_NONE;
			goto done;
		case 0x86: case 0x87: case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8D:
			modrm = true;
			break;
		case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
		case 0x98: case 0x99: case 0xA4: case 0xA5: case 0xAA: case 0xAB: case 0xAC: case 0xAD:
			break;
		case 0xA0: case 0xA1: case 0xA2: case 0xA3: imm = ad32?4:2; break;
		case 0x69: modrm = true; imm = op32?4:2; break;
		case 0x6B: modrm = true; imm = 1; break;
		case 0xC9: break;
		case 0xC6: modrm = true; imm = 1; break;
		case 0xC7: modrm = true; imm = op32?4:2; break;
		default:
			if (b>=0xB0 && b<=0xB7) imm = 1;
			else if (b>=0xB8 && b<=0xBF) imm = op32?4:2;
			else goto done;
		}
		if (modrm) {
			if (p>=end) goto done;
			const Bit8u m = dyn_scan_byte(p++);
			const Bitu mod = m>>6, rm = m&7;
			if (mod!=3) {
				if (ad32) {
					if (rm==4) {
						if (p>=end) goto done;
						if ((dyn_scan_byte(p++)&7)==5 && mod==0) imm += 4;
					} else if (rm==5 && mod==0) imm += 4;
					if (mod==1) imm += 1;
					if (mod==2) imm += 4;
				} else {
					if (rm==6 && mod==0) imm += 2;
					if (mod==1) imm += 1;
					if (mod==2) imm += 2;
				}
			}
		}
		p += imm;
	}
done:
	if (p>end) p = end;
	used = p-start;
	return needed;
}

static FlagsNeeded dyn_flags_needed_at(Bits eip_change) {
	const Bits size = (Bits)(decode.code-decode.code_start);
	if (!mf_functions_num || eip_change<0 || eip_change>=size) return FLAGS_ALL;
	if (!decode.big_op && reg_eip+(Bitu)eip_change>0xFFFF) return FLAGS_ALL;
	Bitu used;
	return dyn_scan_flags(decode.code_start+(Bitu)eip_change,decode.code,used);
}

static FlagsNeeded dyn_flags_needed_next(void) {
	if (!mf_functions_num || decode.page.index>=4096) return FLAGS_ALL;
	const Bitu left = 4096-decode.page.index;
	Bitu used;
	const FlagsNeeded needed = dyn_scan_flags(decode.code,decode.code+(left<48 ? left : 48),used);
	if (needed==FLAGS_ALL || dyn_scan_changed) return FLAGS_ALL;
	while (used--) dyn_cover_byte();	// a part of the block now
	return needed;
}

static void dynrec_load_carry(void) {
	load_cf_quick();
}

static bool exit_flags[2];			// this way needs the flags of fuse ...
static bool exit_flags_carry[2];	// ... and of fuse_carry
static FlagSource exit_source,exit_source_carry;	// copies, filling in a branch clears fuse

static void dyn_plan_exit_flags(FlagsNeeded way0,FlagsNeeded way1,bool can_make) {
	exit_flags[0] = exit_flags[1] = exit_flags_carry[0] = exit_flags_carry[1] = false;
	exit_source = fuse;
	exit_source_carry = fuse_carry;
	const Bitu num = mf_functions_num;
	if (!num) return;
	const auto& last = mf_functions[num-1];
	const bool none = way0==FLAGS_NONE && way1==FLAGS_NONE;
	const bool incdec = last.ftype>=t_INCb && last.ftype<=t_DECd;
	const bool fused = fuse.kind!=FUSE_NONE && last.pos==fuse.pos;
	if (none) {
		for (Bitu i=0;i<num;i++) {
			if (fused && fuse.kind!=FUSE_INCDEC && i==num-1) gen_fill_flag_code_registers(fuse);
			else gen_fill_function_ptr(mf_functions[i].pos,mf_functions[i].fct_ptr,mf_functions[i].ftype);
		}
	} else if (incdec) {
		if (way0==FLAGS_ALL && way1==FLAGS_ALL) return;
		const bool make = way0==FLAGS_ALL || way1==FLAGS_ALL;
		if (make && (!can_make || !fused)) return;
		gen_fill_function_ptr(last.pos,last.fct_ptr,last.ftype);
		exit_flags[0] = way0==FLAGS_ALL;
		exit_flags[1] = way1==FLAGS_ALL;
		if (can_make && fused && num==2 && fuse_carry.kind!=FUSE_NONE && mf_functions[0].pos==fuse_carry.pos &&
			(way0==FLAGS_NONE || way1==FLAGS_NONE)) {
			gen_fill_flag_code_registers(fuse_carry);
			exit_flags_carry[0] = way0!=FLAGS_NONE;
			exit_flags_carry[1] = way1!=FLAGS_NONE;
		}
	} else if (can_make && fused && num==1 && (way0==FLAGS_NONE || way1==FLAGS_NONE)) {
		gen_fill_flag_code_registers(fuse);
		exit_flags[0] = way0!=FLAGS_NONE;
		exit_flags[1] = way1!=FLAGS_NONE;
	} else return;
	mf_functions_num = 0;
}

static void dyn_make_exit_flags(Bitu way) {
	if (exit_flags_carry[way]) gen_make_flags(exit_source_carry);
	if (exit_flags[way]) {
		// inc and dec keep the carry
		if (exit_source.kind==FUSE_INCDEC && !gen_make_carry(exit_source_carry))
			cache.pos += do_gen_call((void*)&dynrec_load_carry, (Bit32u*)cache.pos, false);
		gen_make_flags(exit_source);
	}
}

#include "ppc64be_direct.h"
#include "ppc64be_sched.h"
