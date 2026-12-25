/*
	PowerPC backend: x87 instructions translated to FPU instructions, for flat
	blocks. The results are the same as those of the C functions in
	fpu_instructions.h; what is not here still calls them. See ppc64be_fpstate.h
	for the register table.
*/

static INLINE void fp_op(int d,int a,int b,int c,Bitu xo) {	// short form: a, b, c
	cache_addd(63u<<26 | (Bit32u)d<<21 | (Bit32u)a<<16 | (Bit32u)b<<11 | (Bit32u)c<<6 | (Bit32u)xo<<1);
}
static INLINE void fp_add(int d,int a,int b) { fp_op(d, a, b, 0, 21); }
static INLINE void fp_sub(int d,int a,int b) { fp_op(d, a, b, 0, 20); }
static INLINE void fp_mul(int d,int a,int c) { fp_op(d, a, 0, c, 25); }
static INLINE void fp_div(int d,int a,int b) { fp_op(d, a, b, 0, 18); }
static INLINE void fp_select(int d,int a,int c,int b) { fp_op(d, a, b, c, 23); }	// a>=0 ? c : b
static INLINE void fp_unary(int d,int b,Bitu xo) { fp_op(d, 0, b, 0, xo); }
enum { FP_NEG = 40, FP_ABS = 264, FP_RSP = 12, FP_CTIW = 14, FP_CTIWZ = 15, FP_CTID = 814, FP_CTIDZ = 815, FP_CFID = 846 };

static INLINE int fp_phys(Bitu i) { return (fp.top+(int)i)&7; }

// host register with the value of a register
static int fp_value(int p) {
	if (fp.value[p]<0) {
		const int r = fp_alloc();
		fp_memory(50, r, &fpu.regs[p].d);                               // lfd
		fp.value[p] = (Bit8s)r;
	}
	fp_locked |= 1u<<fp.value[p];
	return fp.value[p];
}

static INLINE void fp_put(int p,int r) {
	fp.value[p] = (Bit8s)r;
	fp.dirty |= 1u<<p;
}

static INLINE void fp_put_tag(int p,int tag) {
	fp.tag[p] = (Bit8s)tag;
	fp.tag_dirty |= 1u<<p;
}

static INLINE bool fp_tag_in_memory(int p) { return fp.tag[p]==FP_TAG_MEMORY || fp.tag[p]==FP_TAG_USED; }

static void fp_push(int r,int tag) {
	fp.top = (fp.top-1)&7;
	fp_put(fp.top, r);
	fp_put_tag(fp.top, tag);
}

static void fp_pop(void) {
	fp_put_tag(fp.top, TAG_Empty);
	fp.top = (fp.top+1)&7;
}

static void fp_copy(int from,int to) {
	if (from==to) return;
	fp_put(to, fp_value(from));
	if (fp_tag_in_memory(from)) {
		fp_memory(32, 12, &fpu.tags[from]);                             // lwz
		fp_memory(36, 12, &fpu.tags[to]);                               // stw
		fp.tag[to] = fp.tag[from];
		fp.tag_dirty &= ~(1u<<to);
	} else fp_put_tag(to, fp.tag[from]);
}

static void fp_exchange(int a,int b) {
	if (a==b) return;
	const int va = fp_value(a), vb = fp_value(b);
	fp_put(a, vb);
	fp_put(b, va);
	const int ta = fp.tag[a], tb = fp.tag[b];
	const bool ma = fp_tag_in_memory(a), mb = fp_tag_in_memory(b);
	if (mb) fp_memory(32, 12, &fpu.tags[b]);
	if (ma) fp_memory(32, 0, &fpu.tags[a]);
	if (mb) {
		fp_memory(36, 12, &fpu.tags[a]);
		fp.tag[a] = (Bit8s)tb;
		fp.tag_dirty &= ~(1u<<a);
	} else fp_put_tag(a, tb);
	if (ma) {
		fp_memory(36, 0, &fpu.tags[b]);
		fp.tag[b] = (Bit8s)ta;
		fp.tag_dirty &= ~(1u<<b);
	} else fp_put_tag(b, ta);
}

// The first x87 instruction of the block: is the top of the stack where it was?
// fp_finish_guard() puts the right load and number there.
static void fp_guard(void) {
	if (fp_known) return;
	fp_known = true;
	auto& slow = slow_paths[slow_paths_used];
	fp_guard_pos = cache.pos;
	fp_memory(34, 12, &fpu.top);                                        // lbz r12,top
	IMM_OP(10, 0, 12, fp.top);                                          // cmplwi r12,top
	slow.valid = mir_valid;
	slow.dirty = mir_dirty;
	slow.branches[0] = 0;
	slow.branches[1] = cache.pos;
	IMM_OP(16, 6, 2, 0);                                                // bne- slow
	slow_path_done(SLOW_FPGUARD, 0, 0, 0);
	slow_paths[slow_paths_used-1].number = 0xFF00u | fp.top;
}

static void fp_finish_guard(void) {
	if (!fp_guard_pos || !fp_guard_round) return;
	Bit32u * p = (Bit32u*)fp_guard_pos;
	const Bit32u top = p[1]&7, both = (Bit32u)fp_round<<8 | top;
	p[0] = PPC_IMM(40, 12, FC_REGS_ADDR, ppc_addr32(&fpu.round)-ppc_addr32(&cpu_regs)); // lhz r12,round and top
	p[1] = PPC_IMM(10, 0, 12, both);
	for (Bitu i=0;i<slow_paths_used;i++) if (slow_paths[i].kind==SLOW_FPGUARD) slow_paths[i].number = both;
}

// Comparisons with an empty register have another result: let the interpreter do it.
static void fp_check_tag(int p) {
	if (fp.tag[p]!=FP_TAG_MEMORY) return;
	auto& slow = slow_paths[slow_paths_used];
	fp_memory(32, 12, &fpu.tags[p]);                                    // lwz r12,tag
	IMM_OP(10, 0, 12, TAG_Zero);                                        // cmplwi r12,1
	slow.valid = mir_valid;
	slow.dirty = mir_dirty;
	slow.branches[0] = 0;
	slow.branches[1] = cache.pos;
	IMM_OP(16, 14, 1, 0);                                               // bgt- slow
	slow_path_done(SLOW_FPEXIT, 0, 0, 0);
	fp.tag[p] = FP_TAG_USED;
}

static INLINE bool fp_comparable(int p) {
	return fp.tag[p]!=TAG_Empty && fp.tag[p]!=TAG_Weird;
}

static void fp_compare(int a,int b) {
	cache_addd(63u<<26 | 2u<<23 | (Bit32u)a<<16 | (Bit32u)b<<11);       // fcmpu cr2,a,b
	fp.compared = true;
}

enum { FP_F32, FP_F64, FP_I32, FP_I16, FP_I64 };

// read the memory operand
static int fp_read(int type) {
	const HostReg ea = direct_ea();
	const Bitu slot = fp_new_slot();
	if (type==FP_F64 || type==FP_I64) {
		direct_read(ea, HOST_R3, 4);
		IMM_OP(36, HOST_R3, HOST_R1, slot+4);                           // stw
		ppc_addi(FC_ADDR, ea, 4);
		direct_read(FC_ADDR, HOST_R3, 4);
		IMM_OP(36, HOST_R3, HOST_R1, slot);
	} else {
		direct_read(ea, HOST_R3, type==FP_I16 ? 2 : 4);
		if (type==FP_F32) IMM_OP(36, HOST_R3, HOST_R1, slot);
		else {
			if (type==FP_I16) ppc_extsh(HOST_R3, HOST_R3);
			else EXT_OP(HOST_R3, HOST_R3, 0, 986, 0);                   // extsw
			IMM_OP(62, HOST_R3, HOST_R1, slot);                         // std
		}
	}
	const int d = fp_alloc();
	IMM_OP(type==FP_F32 ? 48 : 50, d, HOST_R1, slot);                   // lfs/lfd
	if (type<=FP_F64) return d;
	const int i = fp_alloc();
	fp_unary(i, d, FP_CFID);
	return i;
}

static void fp_write_float(int type) {
	const int v = fp_value(fp.top);
	const Bitu slot = fp_new_slot();
	if (type==FP_F32) {
		const int t = fp_alloc();
		fp_unary(t, v, FP_RSP);
		IMM_OP(52, t, HOST_R1, slot);                                   // stfs
	} else IMM_OP(54, v, HOST_R1, slot);                                // stfd
	const HostReg ea = direct_ea();
	if (type==FP_F64) {
		IMM_OP(32, HOST_R3, HOST_R1, slot+4);                           // lwz
		direct_write(ea, HOST_R3, 4);
		ppc_addi(FC_ADDR, ea, 4);
		IMM_OP(32, HOST_R3, HOST_R1, slot);
		direct_write(FC_ADDR, HOST_R3, 4);
	} else {
		IMM_OP(32, HOST_R3, HOST_R1, slot);
		direct_write(ea, HOST_R3, 4);
	}
}

// store as an integer; like FROUND(): numbers that are too big become the smallest one
static void fp_write_int(int type) {
	const bool wide = type==FP_I64;
	int v = fp_value(fp.top);
	const int low = fp_const(wide ? FPC_LOW64 : FPC_LOW32);
	int limit = fp_const(wide ? FPC_LIMIT64 : FPC_LIMIT32);
	if (fp_round==ROUND_Nearest && !wide) limit = fp_const(FPC_LIMIT_NEAREST);
	if (fp_round==ROUND_Down || fp_round==ROUND_Up) {
		// go to an integer and correct that by one if it is on the wrong side
		const int t = fp_alloc(), n = fp_alloc(), one = fp_const(FPC_ONE);
		fp_unary(t, v, FP_CTID);
		fp_unary(n, t, FP_CFID);
		const int m = fp_alloc();
		if (fp_round==ROUND_Down) {
			fp_sub(t, v, n);
			fp_sub(m, n, one);
		} else {
			fp_sub(t, n, v);
			fp_add(m, n, one);
		}
		fp_select(m, t, n, m);
		v = m;
	}
	const int d = fp_alloc();
	fp_sub(d, v, limit);
	fp_select(d, d, low, v);
	if (fp_round==ROUND_Nearest) fp_unary(d, d, wide ? FP_CTID : FP_CTIW);
	else fp_unary(d, d, wide ? FP_CTIDZ : FP_CTIWZ);
	const Bitu slot = fp_new_slot();
	IMM_OP(54, d, HOST_R1, slot);                                       // stfd
	const HostReg ea = direct_ea();
	IMM_OP(32, HOST_R3, HOST_R1, slot+4);
	direct_write(ea, HOST_R3, 4);
	if (wide) {
		ppc_addi(FC_ADDR, ea, 4);
		IMM_OP(32, HOST_R3, HOST_R1, slot);
		direct_write(FC_ADDR, HOST_R3, 4);
	}
}

// can FIST be made for the rounding mode of this moment?
static bool fp_rounding(bool wide) {
	if (fp_round_changes[decode.code_start&4095]) return false;	// it changes here
	if (wide && (fp_round==ROUND_Down || fp_round==ROUND_Up)) return false;
	fp_guard_round = true;
	return true;
}

// FNSTSW AX behind a comparison in the same block
static void fp_status_to_ax(void) {
	cache_addd(0x7C100026 | (Bit32u)HOST_R0<<21 | 0x20u<<12);           // mfocrf r0,cr2
	fp_memory(40, 12, &fpu.sw);                                         // lhz r12,sw
	fp_memory(32, HOST_R10, &fpu.rot_sw);                               // lwz r10,rot_sw
	ppc_rlwinm(11, HOST_R0, 17, 23, 23);                                // less: C0
	ppc_rlwinm(12, 12, 0, 22, 16);                                      // clear C3, the top and C2
	ppc_addi(HOST_R10, HOST_R10, (Bit32u)fp.top<<11);
	ppc_rlwinm(12, 12, 0, 24, 22);                                      // clear C0
	ppc_rlwinm(HOST_R10, HOST_R10, 0, 18, 20);
	ppc_or(12, 12, 11);
	ppc_rlwinm(11, HOST_R0, 25, 17, 17);                                // equal: C3
	ppc_or(12, 12, HOST_R10);
	ppc_or(12, 12, 11);
	const HostReg eax = mir_use(DRC_REG_EAX);
	ppc_rlwimi(eax, 12, 0, 16, 31);
	mir_written(DRC_REG_EAX);
	IMM_OP(25, 12, 12, 1);                                              // oris r12,r12,1
	fp_memory(36, 12, &fpu.lazy_sw);
	fp.compared = false;
}

// d = st op x
static int fp_arithmetic(Bitu op,int st,int x) {
	const int d = fp_alloc();
	switch (op) {
	case 0: fp_add(d, st, x); break;
	case 1: fp_mul(d, st, x); break;
	case 4: fp_sub(d, st, x); break;
	case 5: fp_sub(d, x, st); break;
	case 6: fp_div(d, st, x); break;
	default: fp_div(d, x, st); break;
	}
	return d;
}

// The current instruction. false: the C functions have to do it.
static bool fp_translate(void) {
	const Bitu op = ins.op, reg = ins.reg, rm = ins.rm;
	const int st = fp.top;
	if (ins.mod!=3) {
		if (!(op&1)) {	// arithmetic with memory
			static const Bit8u types[4] = { FP_F32, FP_I32, FP_F64, FP_I16 };
			const bool compare = reg==2 || reg==3;
			if (compare && !fp_comparable(st)) return false;
			direct_accept();
			fp_guard();
			if (compare) fp_check_tag(st);
			const int x = fp_read(types[(op-0xD8)>>1]);
			const int v = fp_value(st);
			if (compare) {
				fp_compare(v, x);
				if (reg==3) fp_pop();
			} else fp_put(st, fp_arithmetic(reg, v, x));
			return true;
		}
		int type;
		switch (op) {
		case 0xD9: type = FP_F32; break;
		case 0xDB: type = FP_I32; break;
		case 0xDD: type = FP_F64; break;
		default:
			if (reg==5 || reg==7) type = FP_I64;
			else if (!reg) type = FP_I16;
			else return false;
			break;
		}
		if (op==0xDF ? reg==7 : (reg==2 || reg==3)) {
			if (type>=FP_I32 && !fp_rounding(type==FP_I64)) return false;
			direct_accept();
			fp_guard();
			if (type>=FP_I32) fp_write_int(type);
			else fp_write_float(type);
			if (reg!=2) fp_pop();
			return true;
		}
		if (reg && op!=0xDF) return false;
		direct_accept();
		fp_guard();
		fp_push(fp_read(type), TAG_Valid);
		return true;
	}
	const int other = fp_phys(rm);
	switch (op) {
	case 0xD8: case 0xDC: case 0xDE: case 0xDA: {
		bool compare = reg==2 || reg==3;
		int pops = op==0xDE;
		int with = other;
		if (op==0xDA) {	// only FUCOMPP
			if (reg!=5 || rm!=1) return false;
			compare = true;
			pops = 2;
		} else if (op==0xDE && reg==3) {	// FCOMPP
			if (rm!=1) return false;
			pops = 2;
		} else if (compare && reg==3) pops = 1;
		if (compare) {
			if (!fp_comparable(st) || !fp_comparable(with)) return false;
			direct_accept();
			fp_guard();
			fp_check_tag(st);
			fp_check_tag(with);
			const int v = fp_value(st);
			fp_compare(v, fp_value(with));
		} else {
			direct_accept();
			fp_guard();
			const int a = fp_value(st), b = fp_value(other);
			if (op==0xD8) fp_put(st, fp_arithmetic(reg, a, b));
			// the two directions of SUB and DIV are exchanged here
			else fp_put(other, fp_arithmetic(reg>=4 ? reg^1 : reg, b, a));
		}
		while (pops--) fp_pop();
		return true;
	}
	case 0xD9:
		switch (reg) {
		case 0: case 1: case 2: case 3: break;
		case 4: if (rm>1 && rm!=4) return false; break;
		case 5: if (rm==7) return false; break;
		default: return false;
		}
		if (reg==4 && rm==4 && !fp_comparable(st)) return false;
		direct_accept();
		if (reg==2) return true;	// FNOP
		fp_guard();
		switch (reg) {
		case 0: {	// FLD ST(i)
			fp_value(other);
			fp.top = (fp.top-1)&7;
			if (other==fp.top) { fp_put_tag(other, TAG_Valid); break; }	// FLD ST(7)
			fp_copy(other, fp.top);
			break;
		}
		case 1: fp_exchange(st, other); break;
		case 3:
			fp_copy(st, other);
			fp_pop();
			break;
		case 4: {
			if (rm==4) fp_check_tag(st);
			const int v = fp_value(st);
			if (rm==4) fp_compare(v, fp_const(FPC_ZERO));
			else {
				const int d = fp_alloc();
				fp_unary(d, v, rm ? FP_ABS : FP_NEG);
				fp_put(st, d);
			}
			break;
		}
		default: {
			static const Bit8u consts[7] = { FPC_ONE, FPC_L2T, FPC_L2E, FPC_PI, FPC_LG2, FPC_LN2, FPC_ZERO };
			fp_push(fp_const(consts[rm]), rm==6 ? TAG_Zero : TAG_Valid);
			break;
		}
		}
		return true;
	case 0xDD:
		if (reg>5) return false;
		if (reg>=4 && (!fp_comparable(st) || !fp_comparable(other))) return false;
		direct_accept();
		fp_guard();
		switch (reg) {
		case 0: fp_put_tag(other, TAG_Empty); break;	// FFREE
		case 1: fp_exchange(st, other); break;
		case 2: case 3: fp_copy(st, other); break;
		default: {
			fp_check_tag(st);
			fp_check_tag(other);
			const int v = fp_value(st);
			fp_compare(v, fp_value(other));
			break;
		}
		}
		if (reg==3 || reg==5) fp_pop();
		return true;
	case 0xDF:
		if (reg==4) {
			if (rm || !fp.compared) return false;
			direct_accept();
			fp_status_to_ax();
			return true;
		}
		if (reg>4) return false;
		direct_accept();
		fp_guard();
		if (!reg) fp_put_tag(other, TAG_Empty);
		else if (reg==1) fp_exchange(st, other);
		else fp_copy(st, other);
		if (reg!=1) fp_pop();
		return true;
	default: return false;
	}
}

// What do the C functions do to the top of the stack? They may change anything
// else; fp_end: the block has to end behind this instruction.
static int fp_effect(void) {
	const Bitu op = ins.op, reg = ins.reg, rm = ins.rm;
	if (ins.mod!=3) {
		if (!(op&1)) return reg==3 ? 1 : 0;
		if (op==0xD9 && reg>=4) {
			if (reg<=5) fp_end = true;	// FLDENV, FLDCW
			return 0;
		}
		if (op==0xDD && reg>=4) {
			if (reg!=7) fp_end = true;	// FRSTOR, FSAVE
			return 0;
		}
		if (op==0xDF && (reg==4 || reg==5)) return -1;
		if (op==0xDF && reg>=6) return 1;
		if (op==0xDB && reg>=5) return reg==5 ? -1 : reg==7 ? 1 : 0;
		return reg==0 ? -1 : reg==3 ? 1 : 0;
	}
	switch (op) {
	case 0xD8: case 0xDC: return reg==3 ? 1 : 0;
	case 0xD9:
		if (reg==0) return -1;
		if (reg==3) return 1;
		if (reg==5) return rm==7 ? 0 : -1;
		if (reg==6) {
			static const Bit8s effect[8] = { 0,1,-1,1,-1,0,-1,1 };
			return effect[rm];
		}
		if (reg==7) return rm==1 ? 1 : rm==3 ? -1 : 0;
		return 0;
	case 0xDA: return reg==5 && rm==1 ? 2 : 0;
	case 0xDB:
		if (reg==4 && rm==3) fp_end = true;	// FNINIT
		return 0;
	case 0xDD: return reg==3 || reg==5 ? 1 : 0;
	case 0xDE: return reg==3 ? (rm==1 ? 2 : 0) : 1;
	default: return reg==0 || reg==2 || reg==3 ? 1 : 0;
	}
}

// An x87 instruction in a flat block. true: done, false: the decoder calls the C
// functions, everything is ready for that.
static bool fp_instruction(void) {
#ifdef __linux__
	static const bool off = getenv("NOFPU")!=0;	// test builds
	if (off) return false;
#endif
	fp_locked = 0;
	if (fp_translate()) return true;
	fp_flush();
	fp_forget();
	fp.top = fp.mem_top = (Bit8u)((fp.top+fp_effect())&7);
	return false;
}

// The decoder does an instruction that was not looked at: it could be one for the
// x87, and nothing is known behind it.
static void fp_unknown(void) {
	fp_flush();
	fp_forget();
	if (dyn_flat) fp_end = true;
}
