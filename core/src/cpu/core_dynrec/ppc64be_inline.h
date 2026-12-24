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
	Memory access: look up the page in the TLB and access host memory. The rare
	cases (page without host memory, access across a page border) are handled
	by the C functions, called from code at the end of the block.
*/
enum SlowKind { SLOW_READ, SLOW_WRITE, SLOW_PUSH, SLOW_POP };
static struct {
	SlowKind kind;
	const Bit8u* branches[2];
	const Bit8u* back;
	HostReg addr,val;
	Bitu size;
	Bitu eip_change,cycles;
} slow_paths[128];
static Bitu slow_paths_used = 0;

// r9 = host address of the guest address in reg; clobbers r0
static void gen_host_address(HostReg reg,Bitu size,bool write) {
	const Bit32u table = write ? ppc_addr32(&paging.tlb.write[0]) : ppc_addr32(&paging.tlb.read[0]);
	const Bitu shift = sizeof(HostPt)==8 ? 3 : 2;
	auto& slow = slow_paths[slow_paths_used];
	slow.branches[0] = slow.branches[1] = 0;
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
	slow.addr = addr;
	slow.val = val;
	slow.size = size;
	slow.back = cache.pos;
	slow.eip_change = decode.op_start-decode.code_start;
	slow.cycles = decode.cycles;
}

static bool dyn_inline_read(HostReg reg_addr,HostReg reg_dst,Bitu size) {
	if (slow_paths_used>=128) return false;
	if (reg_addr<=HOST_R10 && reg_addr!=HOST_R9) { } else if (reg_addr!=FC_ADDR) return false;
	gen_host_address(reg_addr, size, false);
	gen_guest_load(reg_dst, size);
	slow_path_done(SLOW_READ, reg_addr, reg_dst, size);
	return true;
}

static bool dyn_inline_write(HostReg reg_addr,HostReg reg_val,Bitu size) {
	if (slow_paths_used>=128 || reg_addr==FC_OP2) return false;
	gen_host_address(reg_addr, size, true);
	gen_guest_store(reg_val, size);
	slow_path_done(SLOW_WRITE, reg_addr, reg_val, size);
	return true;
}

// r10 = new stack offset within the stack mask, r11 = mask
// push: value in FC_OP1; pop: value to FC_RETOP
static void gen_stack_access(bool push,Bitu size) {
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

static void dyn_fill_slow_paths(void) {
	for (Bitu i=0; i<slow_paths_used; i++) {
		auto& slow = slow_paths[i];
		for (const Bit8u* b : slow.branches) if (b) {
			const Bits len = cache.pos-b;
			if (len>=0x8000) E_Exit("DYNREC: branch out of range");
			((Bit16u*)b)[1] = (Bit16u)len;
		}
		if (slow.kind==SLOW_PUSH || slow.kind==SLOW_POP) {
			// these may run a page fault handler: load all registers again
			const bool dword = slow.size==4;
			if (slow.kind==SLOW_PUSH) {
				if (!dword) gen_extend_word(false, FC_OP1);
				gen_call_code(dword ? (void*)&dynrec_push_dword : (void*)&dynrec_push_word);
			} else gen_call_code(dword ? (void*)&dynrec_pop_dword : (void*)&dynrec_pop_word);
			cache_addd(0x48000001 | ((mir_reload_addr-ppc_addr32(cache.pos)) & 0x03FFFFFC)); // bl reload
		} else {
			const bool read = slow.kind==SLOW_READ;
			void* func;
			if (read) func = slow.size==4 ? (void*)&mem_readd_checked_drc :
				slow.size==2 ? (void*)&mem_readw_checked_drc : (void*)&mem_readb_checked_drc;
			else {
				func = slow.size==4 ? (void*)&mem_writed_checked_drc :
					slow.size==2 ? (void*)&mem_writew_checked_drc : (void*)&mem_writeb_checked_drc;
				gen_mov_regs(FC_OP2, slow.val);
				if (slow.size==2) gen_extend_word(false, FC_OP2);
				if (slow.size==1) gen_extend_byte(false, FC_OP2);
			}
			gen_load_param_reg(slow.addr, 0);
			gen_call_code(func);
			save_info_dynrec[used_save_info_dynrec].branch_pos = gen_create_branch_long_nonzero(FC_RETOP, false);
			save_info_dynrec[used_save_info_dynrec].cycles = slow.cycles;
			save_info_dynrec[used_save_info_dynrec].eip_change = slow.eip_change;
			if (!cpu.code.big) save_info_dynrec[used_save_info_dynrec].eip_change &= 0xffff;
			save_info_dynrec[used_save_info_dynrec].type = db_exception;
			used_save_info_dynrec++;
			mir_load(MIR_CYCLES); // video memory takes cycles
			if (read) {
				if (slow.size==1) gen_mov_byte_to_reg_low(slow.val, &core_dynrec.readdata);
				else gen_mov_word_to_reg(slow.val, &core_dynrec.readdata, slow.size==4);
			}
		}
		gen_jump_code(ppc_addr32(slow.back));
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

	HostReg a = HOST_R24, b = HOST_R25;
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
	return block ? (Bitu)block->cache.start : 0;
}

static void dyn_return_indirect(void) {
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
