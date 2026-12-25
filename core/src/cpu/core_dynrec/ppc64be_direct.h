/*
	Direct translation of the common instructions.

	The decoder's own way loads the operands into parameter registers, calls or
	inlines an operation and stores the result: about 20 host instructions for
	one DOS instruction. The functions here work on the registers that hold the
	emulated ones (see mir_use) and only make the flags that something reads.
	Everything they do not know is left to the decoder.

	Flags in registers: r28 is 0 if the flags are where the rest of DOSBox
	expects them (lflags and reg_flags). Otherwise bits 0-7 are the t_ type of
	the last instruction that set all flags (0: they are in lflags), with
		subtraction, cmp	r24 = first operand, r25 = second operand
		addition			r24 = result, r25 = first operand
		logic				r24 = result
		shift				r24 = operand, r25 = count
		neg					r24 = operand
		adc, sbb			r24, r25 = operands, bit 16 of r28 = carry before it
		double shift		r24 = operand, r25 = count, r26 = result
	and bits 8-13 are the type of a later inc or dec (0: none) with the result
	in r26, which keeps the carry of the other one. If bit 19 is set, bit 17 is
	the carry, and if bit 15 is set, bit 14 is the overflow, whatever the rest
	says (rotate, multiply, bit test). Jumps from block to block leave them
	there; flags_store_addr puts them into memory.
*/

enum { OVER_CARRY = 1<<19, OVER_OVERFLOW = 1<<15 };

static void dynrec_store_flags(Bit32u r24,Bit32u r25,Bit32u r26,Bit32u r28) {
	const Bitu type = r28 & 0xFF, incdec = (r28 >> 8) & 0x3F;
	const Bit32u carry = (r28 >> 16) & 1;
	if (type) {
		Bitu size = 4;
		switch (type) {
		case t_ADDb: case t_ORb: case t_ANDb: case t_SUBb: case t_XORb: case t_CMPb: case t_TESTb:
		case t_ADCb: case t_SBBb: case t_SHLb: case t_SHRb: case t_SARb: case t_NEGb: size = 1; break;
		case t_ADDw: case t_ORw: case t_ANDw: case t_SUBw: case t_XORw: case t_CMPw: case t_TESTw:
		case t_ADCw: case t_SBBw: case t_SHLw: case t_SHRw: case t_SARw: case t_NEGw: size = 2; break;
		}
		Bit32u var1 = r24, var2 = r25, res = r24;
		switch (type) {
		case t_SUBb: case t_SUBw: case t_SUBd: case t_CMPb: case t_CMPw: case t_CMPd: res = r24-r25; break;
		case t_ADDb: case t_ADDw: case t_ADDd: var1 = r25; var2 = r24-r25; break;
		case t_SHLb: case t_SHLw: case t_SHLd: res = r24<<r25; break;
		case t_SHRb: res = (r24&0xFF)>>r25; break;
		case t_SHRw: res = (r24&0xFFFF)>>r25; break;
		case t_SHRd: res = r24>>r25; break;
		case t_SARb: res = (Bit32u)((Bit32s)(Bit8s)r24>>r25); break;
		case t_SARw: res = (Bit32u)((Bit32s)(Bit16s)r24>>r25); break;
		case t_SARd: res = (Bit32u)((Bit32s)r24>>r25); break;
		case t_NEGb: case t_NEGw: case t_NEGd: res = 0-r24; break;
		case t_ADCb: case t_ADCw: case t_ADCd: res = r24+r25+carry; lflags.oldcf = carry; break;
		case t_SBBb: case t_SBBw: case t_SBBd: res = r24-(r25+carry); lflags.oldcf = carry; break;
		case t_DSHLd: case t_DSHRd: res = r26; break;	// only needed without a later inc or dec
		}
		const bool shift = (type>=t_SHLb && type<=t_SARd) || type==t_DSHLd || type==t_DSHRd;
		if (size==4) {
			lf_var1d = var1;
			lf_resd = res;
			if (!shift) lf_var2d = var2;
		} else if (size==2) {
			lf_var1w = (Bit16u)var1;
			lf_resw = (Bit16u)res;
			if (!shift) lf_var2w = (Bit16u)var2;
		} else {
			lf_var1b = (Bit8u)var1;
			lf_resb = (Bit8u)res;
			if (!shift) lf_var2b = (Bit8u)var2;
		}
		if (shift) {
			// like the functions in operators.h
			if (type==t_SARb && var2>8) var2 = 8;
			if (type==t_SARw && var2>16) var2 = 16;
			lf_var2b = (Bit8u)var2;
		}
		lflags.type = type;
	}
	if (incdec) {
		load_cf_quick();
		const Bit32u before = incdec<=t_INCd ? r26-1 : r26+1;
		switch (incdec) {
		case t_INCb: case t_DECb: lf_var1b = (Bit8u)before; lf_resb = (Bit8u)r26; break;
		case t_INCw: case t_DECw: lf_var1w = (Bit16u)before; lf_resw = (Bit16u)r26; break;
		default: lf_var1d = before; lf_resd = r26; break;
		}
		lflags.type = incdec;
	}
	if (r28 & (OVER_CARRY | OVER_OVERFLOW)) {
		FillFlags();
		if (r28 & OVER_CARRY) SETFLAGBIT(CF,r28 & (1<<17));
		if (r28 & OVER_OVERFLOW) SETFLAGBIT(OF,r28 & (1<<14));
	}
}

// what the translator knows about the flags
enum {
	FLAGS_UNKNOWN,		// nothing, at the start of a block
	FLAGS_IN_MEMORY,	// r28 is 0
	FLAGS_IN_REGISTERS,	// r28 is not 0; the rest of this structure describes them
	FLAGS_PENDING		// not made yet, the conditional jump behind this instruction does it
};
static struct {
	int state;
	int kind;			// FUSE_NONE: not for a direct comparison
	Bitu size,type;
	// if pending: the operands, or the result in a (not for FUSE_SUB)
	HostReg a,b;
	bool b_imm;
	Bit32u imm;
	bool a_clean;		// a has no rubbish above its size
	bool only_result;	// only a comparison of a with 0 is needed
} dyn_flags;

// more kinds for direct comparisons, only for a jump directly behind
enum {
	FUSE_RESULT = 100,	// a holds the result
	FUSE_BIT,			// a holds the carry, nothing else is known
	FUSE_CARRY			// the carry is in bit 17 of r28, nothing else is known
};

static PhysPt dyn_scanned;	// end of the code that decided about flags
static const Bit8u* dyn_keep_from;	// the scheduler leaves this part alone
static const Bit8u* dyn_keep_to;
static Bit32u dyn_writes[32];		// linear addresses that this block writes to, if known
static Bitu dyn_writes_used;
static bool dyn_writes_unknown;		// an instruction across a page end may write anywhere

static void dyn_direct_start(void) {
	dyn_flat = dyn_is_flat();
	dyn_linear = cpu.code.big && mem_linear_limit!=0;
	dyn_base = dyn_flat ? SegPhys(ds) : 0;
	decode.block->flat = dyn_flat;
	decode.block->linear = mem_linear_limit!=0;
	decode.block->base = dyn_base;
	dyn_flags.state = FLAGS_UNKNOWN;
	dyn_scanned = decode.code_start;
	dyn_keep_from = dyn_keep_to = 0;
	dyn_writes_used = 0;
	dyn_writes_unknown = false;
	fp_start_block();
}

// code that was looked at belongs to the block: if it changes, the block goes
static void dyn_cover_scanned(void) {
	while (decode.code<dyn_scanned) dyn_cover_byte();
}

// did this instruction, translated by the decoder, change DS or SS?
static bool dyn_flat_ends(Bitu opcode) {
	if (!dyn_flat) return false;
	return opcode==0x17 || opcode==0x1F || opcode==0xC5 ||
		(opcode==0x8E && (decode.modrm.reg==DRC_SEG_SS || decode.modrm.reg==DRC_SEG_DS));
}

// PowerPC instructions
static INLINE void ppc_mr(HostReg d,HostReg s) { if (d!=s) EXT_OP(s, d, s, 444, 0); }
static INLINE void ppc_add(HostReg d,HostReg a,HostReg b) { EXT_OP(d, a, b, 266, 0); }
static INLINE void ppc_sub(HostReg d,HostReg a,HostReg b) { EXT_OP(d, b, a, 40, 0); }	// a-b
static INLINE void ppc_and(HostReg d,HostReg a,HostReg b) { EXT_OP(a, d, b, 28, 0); }
static INLINE void ppc_or(HostReg d,HostReg a,HostReg b) { EXT_OP(a, d, b, 444, 0); }
static INLINE void ppc_xor(HostReg d,HostReg a,HostReg b) { EXT_OP(a, d, b, 316, 0); }
static INLINE void ppc_rlwinm(HostReg d,HostReg s,Bitu sh,Bitu mb,Bitu me) { RLW_OP(21, s, d, sh, mb, me, 0); }
static INLINE void ppc_rlwimi(HostReg d,HostReg s,Bitu sh,Bitu mb,Bitu me) { RLW_OP(20, s, d, sh, mb, me, 0); }
static INLINE void ppc_extsb(HostReg d,HostReg s) { EXT_OP(s, d, 0, 954, 0); }
static INLINE void ppc_extsh(HostReg d,HostReg s) { EXT_OP(s, d, 0, 922, 0); }

static void ppc_li(HostReg d,Bit32u imm) {
	if ((Bit32s)(Bit16s)imm==(Bit32s)imm) IMM_OP(14, d, 0, imm);         // li
	else {
		IMM_OP(15, d, 0, imm>>16);                                      // lis
		if (imm & 0xFFFF) IMM_OP(24, d, d, imm);                        // ori
	}
}

static void ppc_addi(HostReg d,HostReg a,Bit32u imm) {
	if ((Bit32s)(Bit16s)imm==(Bit32s)imm) {
		if (imm || d!=a) IMM_OP(14, d, a, imm);                         // addi
		return;
	}
	IMM_OP(15, d, a, (imm+0x8000u)>>16);                                // addis
	if (imm & 0xFFFF) IMM_OP(14, d, d, imm);
}

static void ppc_andi(HostReg d,HostReg a,Bit32u imm) {
	const Bit32u inv = ~imm;
	if (!imm) ppc_li(d, 0);
	else if (!inv) ppc_mr(d, a);
	else if (!((imm+(imm&(0u-imm))) & imm))                             // ones in one piece
		ppc_rlwinm(d, a, 0, __builtin_clz(imm), 31-__builtin_ctz(imm));
	else if (!((inv+(inv&(0u-inv))) & inv))                             // zeros in one piece
		ppc_rlwinm(d, a, 0, 32-__builtin_ctz(inv), __builtin_clz(inv)-1);
	else if (!(imm>>16)) IMM_OP(28, a, d, imm);                         // andi.
	else {
		ppc_li(HOST_R0, imm);
		ppc_and(d, a, HOST_R0);
	}
}

static void ppc_ori(HostReg d,HostReg a,Bit32u imm,bool is_xor) {
	if (imm>>16) {
		IMM_OP(is_xor ? 27 : 25, a, d, imm>>16);                        // xoris/oris
		a = d;
	}
	if (imm & 0xFFFF) IMM_OP(is_xor ? 26 : 24, a, d, imm);              // xori/ori
	else ppc_mr(d, a);
}

// the decoded instruction
static struct {
	Bit8u code[16];
	Bitu len;
	Bitu op;			// 0x100+second byte for 0F
	Bitu size;			// of the operand: 4 or 2, see also direct_size()
	bool ad32;
	int seg;
	bool modrm;
	Bitu mod,reg,rm;
	int base,index;
	Bitu scale;
	Bit32u disp;
	Bit32u imm;
	/*
		Some programs change the numbers inside their own instructions (Duke Nukem 3D
		in its drawing loops). If only the displacement (4 bytes) or the immediate has
		been changed before, direct_decode() returns false and patched is true: the
		instruction can be translated with numbers that are read each time. 0: the
		number is a constant, otherwise its host address.
	*/
	Bitu disp_at,disp_size,imm_at,imm_size;
	bool patched;
	Bit32u disp_host,imm_host;
} ins;

static Bit32u direct_fetch(Bitu size) {
	Bit32u v = 0;
	for (Bitu i=0;i<size;i++) v |= (Bit32u)(ins.len+i<16 ? ins.code[ins.len+i] : 0)<<(8*i);
	ins.len += size;
	return v;
}

// Decode the instruction at decode.code. false: not for us. op is right then
// too if there is one.
static bool direct_decode(void);

// the instructions that use direct_imm()
static bool direct_changing_imm(void) {
	const Bitu op = ins.op;
	switch (op) {
	case 0x80: case 0x81: case 0x82: case 0x83: case 0xA8: case 0xA9: case 0xC6: case 0xC7: return true;
	case 0xC0: case 0xC1: return ins.size==4 && op==0xC1 && ins.reg!=2 && ins.reg!=3;	// not rcl, rcr
	case 0xF6: case 0xF7: return ins.reg==0;
	default: return op<0x40 || (op>=0xB0 && op<=0xBF);
	}
}

static bool direct_decode(void) {
	ins.op = 0x200;
	ins.patched = false;
	ins.disp_size = ins.imm_size = 0;
	ins.disp_host = ins.imm_host = 0;
	if (decode.page.index>=4096) return false;
	Bitu avail = 4096-decode.page.index;
	if (avail>16) avail = 16;
	for (Bitu i=0;i<16;i++) ins.code[i] = i<avail ? mem_readb(decode.code+i) : 0;
	ins.len = 0;
	ins.size = cpu.code.big ? 4 : 2;
	ins.ad32 = cpu.code.big;
	ins.seg = -1;
	for (;;) {
		if (ins.len>4) return false;
		const Bit8u b = (Bit8u)direct_fetch(1);
		if (b==0x66) ins.size = cpu.code.big ? 2 : 4;
		else if (b==0x67) ins.ad32 = !cpu.code.big;
		else if (b==0x26) ins.seg = DRC_SEG_ES;
		else if (b==0x2E) ins.seg = DRC_SEG_CS;
		else if (b==0x36) ins.seg = DRC_SEG_SS;
		else if (b==0x3E) ins.seg = DRC_SEG_DS;
		else if (b==0x64) ins.seg = DRC_SEG_FS;
		else if (b==0x65) ins.seg = DRC_SEG_GS;
		else if (b==0xF0 || b==0xF2 || b==0xF3) {
			// the decoder does these; moving and filling does not change flags
			const Bit8u next = (Bit8u)direct_fetch(1);
			if (b==0xF3 && next>=0xA4 && next<=0xAD && next!=0xA6 && next!=0xA7 && ins.len<=avail) ins.op = next;
			ins.modrm = false;
			return false;
		}
		else {
			ins.op = b;
			break;
		}
	}
	if (ins.op==0x0F) ins.op = 0x100+direct_fetch(1);
	const Bitu op = ins.op, iz = ins.size;
	ins.modrm = false;
	Bitu imm = 0;
	if (op<0x40) {
		if ((op&7)>5) return false;
		if ((op&7)<4) ins.modrm = true;
		else imm = (op&7)==4 ? 1 : iz;
	} else if (op<0x60) {
	} else switch (op) {
	case 0x68: case 0xA9: imm = iz; break;
	case 0x6A: case 0xA8: imm = 1; break;
	case 0x69: case 0x81: case 0xC7: ins.modrm = true; imm = iz; break;
	case 0x6B: case 0x80: case 0x82: case 0x83: case 0xC0: case 0xC1: case 0xC6: case 0x1A4: case 0x1AC: case 0x1BA:
		ins.modrm = true; imm = 1; break;
	case 0x84: case 0x85: case 0x86: case 0x87: case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8D:
	case 0xD0: case 0xD1: case 0xD3: case 0xF6: case 0xF7: case 0xFE: case 0xFF:
	case 0x1AF: case 0x1B6: case 0x1B7: case 0x1BE: case 0x1BF:
	case 0x1A3: case 0x1AB: case 0x1B3: case 0x1BB: case 0x1A5: case 0x1AD:
	case 0x190: case 0x191: case 0x192: case 0x193: case 0x194: case 0x195: case 0x196: case 0x197:
	case 0x198: case 0x199: case 0x19A: case 0x19B: case 0x19C: case 0x19D: case 0x19E: case 0x19F:
		ins.modrm = true; break;
	case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
		ins.modrm = true; break;
	case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
	case 0x60: case 0x61: case 0x98: case 0x99: case 0xC3: case 0xC9: case 0xF8: case 0xF9: case 0xFC: case 0xFD:
		break;
	case 0xA0: case 0xA1: case 0xA2: case 0xA3: imm = ins.ad32 ? 4 : 2; break;
	case 0xE8: imm = iz; break;
	default:
		if (op>=0xB0 && op<=0xB7) imm = 1;
		else if (op>=0xB8 && op<=0xBF) imm = iz;
		else return false;
	}
	ins.base = ins.index = -1;
	ins.scale = 0;
	ins.disp = 0;
	if (ins.modrm) {
		const Bitu m = direct_fetch(1);
		ins.mod = m>>6;
		ins.reg = (m>>3)&7;
		ins.rm = m&7;
		if ((op==0xF6 || op==0xF7) && ins.reg<2) imm = op==0xF6 ? 1 : iz;
		if (ins.mod!=3) {
			Bitu disp = ins.mod==1 ? 1 : ins.mod==2 ? (ins.ad32 ? 4 : 2) : 0;
			if (ins.ad32) {
				ins.base = (int)ins.rm;
				if (ins.rm==4) {
					const Bitu sib = direct_fetch(1);
					ins.base = (int)(sib&7);
					ins.index = (int)((sib>>3)&7);
					ins.scale = sib>>6;
					if (ins.index==4) {
						ins.index = -1;
						ins.scale = 0;
					}
				}
				if (ins.base==5 && ins.mod==0) {
					ins.base = -1;
					disp = 4;
				}
			} else {
				static const Bit8s bases[8] = { 3,3,5,5,-1,-1,5,3 }, indexes[8] = { 6,7,6,7,6,7,-1,-1 };
				ins.base = bases[ins.rm];
				ins.index = indexes[ins.rm];
				if (ins.rm==6 && ins.mod==0) {
					ins.base = -1;
					disp = 2;
				}
			}
			ins.disp_at = ins.len;
			ins.disp_size = disp;
			ins.disp = direct_fetch(disp);
			if (disp==1) ins.disp = (Bit32u)(Bit32s)(Bit8s)ins.disp;
		}
	} else ins.mod = 3;
	ins.imm_at = ins.len;
	ins.imm_size = imm;
	ins.imm = direct_fetch(imm);
	if (op>=0xA0 && op<=0xA3) {
		ins.disp = ins.imm;
		ins.mod = 0;
		ins.disp_at = ins.imm_at;
		ins.disp_size = imm;
		ins.imm_size = 0;
	}
	if (ins.len>avail) return false;
	if (decode.page.invmap) {
		bool changed = false,disp = false,imm = false;
		for (Bitu i=0;i<ins.len;i++) if (decode.page.invmap[decode.page.index+i]) {
			changed = true;
			if (i-ins.disp_at<ins.disp_size && ins.disp_size) disp = true;
			else if (i-ins.imm_at<ins.imm_size && ins.imm_size) imm = true;
			else return false;
		}
		if (changed) {
			const HostPt code = get_tlb_read(decode.code);
			if (!code || (disp && ins.disp_size!=4) || (imm && !direct_changing_imm())) return false;
			if (disp) ins.disp_host = ppc_addr32(code+decode.code+ins.disp_at);
			if (imm) ins.imm_host = ppc_addr32(code+decode.code+ins.imm_at);
			ins.patched = true;
			return false;
		}
	}
	return true;
}

static void direct_accept(void) {
	for (Bitu i=0;i<ins.len;) {
		Bitu size = 0;
		if (ins.disp_host && i==ins.disp_at) size = ins.disp_size;
		if (ins.imm_host && i==ins.imm_at) size = ins.imm_size;
		if (size) {
			// a change here does not end the block
			decode_increase_wmapmask(size);
			decode.code += size;
			decode.page.index += size;
			i += size;
		} else {
			decode_fetchb();
			i++;
		}
	}
	fuse.kind = FUSE_NONE;
}

// the immediate operand, with sign if it is shorter than the operand
static void direct_imm(HostReg d,Bit32u imm) {
	if (!ins.imm_host) ppc_li(d, imm);
	else if (ins.imm_size==1) {
		gen_mov_byte_to_reg_low(d, (void*)(Bitu)ins.imm_host);
		if (ins.op==0x83) ppc_extsb(d, d);
	} else gen_mov_LE_word_to_reg(d, (void*)(Bitu)ins.imm_host, ins.imm_size==4);
}

// address of the memory operand
static HostReg direct_ea(bool with_segment=true) {
	int acc = -1;
	const int base = ins.base, index = ins.index;
	int seg = ins.seg;
	if (seg<0) seg = (base==DRC_REG_ESP || base==DRC_REG_EBP) ? DRC_SEG_SS : DRC_SEG_DS;
	Bit32u start = 0;	// of the segment, if it is a constant
	if (!with_segment) seg = -1;
	else if (dyn_flat && (seg==DRC_SEG_SS || seg==DRC_SEG_DS)) {
		seg = -1;
		start = dyn_base;
	}
	if (index>=0) {
		acc = mir_use(index);
		if (ins.scale) {
			ppc_rlwinm(FC_ADDR, (HostReg)acc, ins.scale, 0, 31-ins.scale);
			acc = FC_ADDR;
		}
	}
	if (base>=0) {
		const HostReg b = mir_use(base);
		if (acc>=0) {
			ppc_add(FC_ADDR, (HostReg)acc, b);
			acc = FC_ADDR;
		} else acc = b;
	}
	if (ins.disp_host) {
		gen_mov_LE_word_to_reg(HOST_R8, (void*)(Bitu)ins.disp_host, true);
		if (acc>=0) ppc_add(FC_ADDR, (HostReg)acc, HOST_R8);
		else ppc_mr(FC_ADDR, HOST_R8);
		if (start) ppc_addi(FC_ADDR, FC_ADDR, start);
		acc = FC_ADDR;
	} else if (!ins.ad32) {
		if (acc<0) ppc_li(FC_ADDR, ins.disp&0xFFFF);
		else {
			if (ins.disp) {
				ppc_addi(FC_ADDR, (HostReg)acc, (Bit32u)(Bit32s)(Bit16s)ins.disp);
				acc = FC_ADDR;
			}
			ppc_rlwinm(FC_ADDR, (HostReg)acc, 0, 16, 31);
		}
		acc = FC_ADDR;
		if (start) ppc_addi(FC_ADDR, FC_ADDR, start);
	} else if (acc<0) {
		ppc_li(FC_ADDR, ins.disp+start);
		acc = FC_ADDR;
	} else if (ins.disp+start) {
		ppc_addi(FC_ADDR, (HostReg)acc, ins.disp+start);
		acc = FC_ADDR;
	}
	if (seg>=0) {
		gen_mov_word_to_reg(HOST_R8, DRCD_SEG_PHYS(seg), true);
		ppc_add(FC_ADDR, (HostReg)acc, HOST_R8);
		acc = FC_ADDR;
	}
	return (HostReg)acc;
}

static void direct_read(HostReg ea,HostReg dst,Bitu size) {
	// frame and stack pointers have a clean upper half
	const bool clean = dyn_flat && !dyn_base && ins.ad32 && ins.index<0 && ins.seg<0 && (ins.base==DRC_REG_ESP || ins.base==DRC_REG_EBP);
	dyn_linear_read(ea, dst, size, clean);
}

// remember the address of a write that does not depend on registers
static void direct_note_write(void) {
	if (ins.mod==3 || ins.base>=0 || ins.index>=0) return;
	if (dyn_writes_used<32) dyn_writes[dyn_writes_used++] = ins.disp+Segs.phys[ins.seg<0 ? DRC_SEG_DS : ins.seg];
	else dyn_writes_unknown = true;
}

static void direct_write(HostReg ea,HostReg val,Bitu size) {
	direct_note_write();
	if (!dyn_inline_write(ea, val, size)) E_Exit("DYNREC: too many memory accesses");
}

// Host register with general register n, tmp is used for the second byte.
// There may be rubbish above size.
static HostReg direct_get(Bitu n,Bitu size,HostReg tmp) {
	if (size>1 || n<4) return mir_use((int)n);
	ppc_rlwinm(tmp, mir_use((int)n-4), 24, 24, 31);
	return tmp;
}

static void direct_put(Bitu n,Bitu size,HostReg src) {
	if (size==4) {
		ppc_mr(HOST_MIR(n), src);
		mir_written((int)n);
		return;
	}
	const int i = size==1 ? (int)(n&3) : (int)n;
	const HostReg m = mir_use(i);
	if (size==2) ppc_rlwimi(m, src, 0, 16, 31);
	else if (n<4) ppc_rlwimi(m, src, 0, 24, 31);
	else ppc_rlwimi(m, src, 8, 16, 23);
	mir_written(i);
}

/*
	Which flags are needed? Look at the code behind the instruction, that code
	has to stay the same for the life of the block.
*/
static FlagsNeeded direct_needed(PhysPt p) {
	const Bitu index = decode.page.index+(p-decode.code);
	if (index>=4096) return FLAGS_ALL;
	const Bitu left = 4096-index;
	Bitu used;
	const FlagsNeeded needed = dyn_scan_flags(p,p+(left<48 ? left : 48),used);
	if (needed==FLAGS_ALL || dyn_scan_changed) return FLAGS_ALL;
	if (p+used>dyn_scanned) dyn_scanned = p+used;
	return needed;
}

// flags needed at the target of a jump, only known inside the block; end: of the jump
static FlagsNeeded direct_needed_at(PhysPt end,Bits offset) {
	const Bits target = (Bits)(end-decode.code_start)+offset;
	if (target<0 || target>=(Bits)(end-decode.code_start)) return FLAGS_ALL;
	Bitu used;
	return dyn_scan_flags(decode.code_start+(Bitu)target,end,used);
}

// the conditional jump at decode.code
static struct {
	BranchTypes type;
	Bitu len;
	Bits offset;
	FlagsNeeded needed[2];	// behind it, at its target
} jcc;

static bool direct_find_jcc(void) {
	const Bitu index = decode.page.index;
	if (index>=4096-6) return false;
	const PhysPt p = decode.code;
	const Bit8u b = mem_readb(p);
	if (b>=0x70 && b<=0x7F) {
		jcc.type = (BranchTypes)(b&15);
		jcc.offset = (Bit8s)mem_readb(p+1);
		jcc.len = 2;
	} else if (b==0x0F && cpu.code.big) {
		const Bit8u b2 = mem_readb(p+1);
		if (b2<0x80 || b2>0x8F) return false;
		jcc.type = (BranchTypes)(b2&15);
		jcc.offset = (Bit32s)mem_readd(p+2);
		jcc.len = 6;
	} else return false;
	if (decode.page.invmap) {
		for (Bitu i=0;i<jcc.len;i++) if (decode.page.invmap[index+i]) return false;
	}
	jcc.needed[0] = direct_needed(p+jcc.len);
	jcc.needed[1] = cpu.code.big ? direct_needed_at(p+jcc.len, jcc.offset) : FLAGS_ALL;
	return true;
}

// How to treat the flags of an instruction, decided before it is translated
enum FlagPlan { PLAN_NONE, PLAN_REGISTERS, PLAN_JUMP, PLAN_JUMP_RESULT };
static FlagPlan direct_plan(int kind,Bitu left) {
	InvalidateFlags();	// nothing reads the ones of the instructions before
	const FlagsNeeded needed = direct_needed(decode.code);
	if (needed==FLAGS_NONE) return PLAN_NONE;
	if (left && direct_find_jcc()) {
		const int cond = jcc.type & ~1;
		const bool dead = jcc.needed[0]==FLAGS_NONE && jcc.needed[1]==FLAGS_NONE;
		if (cond==BR_Z || cond==BR_S) return dead ? PLAN_JUMP_RESULT : PLAN_JUMP;
		if (kind==FUSE_SUB && cond!=BR_O && cond!=BR_P) return PLAN_JUMP;
		if (kind==FUSE_LOGIC && (cond==BR_BE || cond==BR_L || cond==BR_LE)) return PLAN_JUMP;
	}
	return PLAN_REGISTERS;
}

static void direct_flags_pending(int kind,Bitu size,Bitu type,HostReg a) {
	dyn_flags.state = FLAGS_PENDING;
	dyn_flags.kind = kind;
	dyn_flags.size = size;
	dyn_flags.type = type;
	dyn_flags.a = a;
	dyn_flags.a_clean = false;
	dyn_flags.only_result = false;
}

static void direct_flags_type(int kind,Bitu size,Bitu type) {
	if (kind==FUSE_INCDEC) {
		IMM_OP(14, HOST_R0, 0, type);                                   // li r0,type
		ppc_rlwimi(HOST_R28, HOST_R0, 8, 16, 23);
	} else IMM_OP(14, HOST_R28, 0, type);                               // li r28,type
	dyn_flags.state = FLAGS_IN_REGISTERS;
	dyn_flags.kind = kind;
	dyn_flags.size = size;
	dyn_flags.type = type;
}

// make the flags of the instruction before
static void direct_make_pending(void) {
	if (dyn_flags.only_result) E_Exit("DYNREC: flags are lost");
	switch (dyn_flags.kind) {
	case FUSE_SUB:
		ppc_mr(HOST_R24, dyn_flags.a);
		if (dyn_flags.b_imm) ppc_li(HOST_R25, dyn_flags.imm);
		else ppc_mr(HOST_R25, dyn_flags.b);
		break;
	case FUSE_LOGIC: ppc_mr(HOST_R24, dyn_flags.a); break;
	case FUSE_INCDEC: ppc_mr(HOST_R26, dyn_flags.a); break;
	default: E_Exit("DYNREC: unknown flags");
	}
	direct_flags_type(dyn_flags.kind, dyn_flags.size, dyn_flags.type);
}

static void dyn_settle_flags(void) {
	if (dyn_flags.state==FLAGS_PENDING) direct_make_pending();
}

// the decoder's code reads and writes the flags in memory
static void direct_flags_to_memory(void) {
	dyn_settle_flags();
	if (dyn_flags.state!=FLAGS_IN_MEMORY) gen_call_stub(flags_store_addr);
	dyn_flags.state = FLAGS_IN_MEMORY;
}

// The carry is bit n of c now, and the overflow bit m of o; the rest stays
static void direct_new_carry(HostReg c,Bitu n) {
	ppc_rlwimi(HOST_R28, c, (17-n)&31, 14, 14);
	IMM_OP(25, HOST_R28, HOST_R28, OVER_CARRY>>16);                     // oris r28,r28,8
	dyn_flags.state = FLAGS_IN_REGISTERS;
	dyn_flags.kind = FUSE_CARRY;
	dyn_flags.size = 4;
}
static void direct_new_overflow(HostReg o,Bitu m) {
	ppc_rlwimi(HOST_R28, o, (14-m)&31, 17, 17);
	IMM_OP(24, HOST_R28, HOST_R28, OVER_OVERFLOW);                      // ori r28,r28,0x8000
}

// Compare for a conditional jump; the jump is bc bo,bi. false: not possible.
static bool direct_compare(BranchTypes type,Bitu &bo,Bitu &bi,bool test) {
	enum { LT, GT, EQ };
	const int cond = type & ~1, kind = dyn_flags.kind;
	const Bitu size = dyn_flags.size;
	const bool pending = dyn_flags.state==FLAGS_PENDING;
	const bool negated = type & 1;
	if (kind==FUSE_NONE || cond==BR_O || cond==BR_P) return false;
	bo = negated ? 4 : 12;
	switch (cond) {
	case BR_Z: bi = EQ; break;
	case BR_BE: case BR_LE: bi = GT; bo = negated ? 12 : 4; break;
	default: bi = LT; break;
	}
	if (kind==FUSE_CARRY) {
		if (cond!=BR_B) return false;
		if (test) return true;
		bi = EQ;
		bo = negated ? 12 : 4;
		ppc_rlwinm(HOST_R5, HOST_R28, 15, 31, 31);
		IMM_OP(11, 0, HOST_R5, 0);                                      // cmpwi r5,0
		return true;
	}
	HostReg a = pending ? dyn_flags.a : kind==FUSE_INCDEC ? HOST_R26 : HOST_R24;
	if (kind==FUSE_RESULT || kind==FUSE_BIT) {
		if ((cond==BR_B)!=(kind==FUSE_BIT) || (kind==FUSE_RESULT && cond!=BR_Z && cond!=BR_S)) return false;
		a = dyn_flags.a;
		if (kind==FUSE_BIT) {
			bi = EQ;	// the carry is set if a is not 0
			bo = negated ? 12 : 4;
		}
	}
	const bool result = kind!=FUSE_SUB || (pending && dyn_flags.only_result);
	if (!result && cond!=BR_S) {
		if (test) return true;
		const bool is_signed = cond==BR_L || cond==BR_LE;
		HostReg b = pending ? dyn_flags.b : HOST_R25;
		const bool b_imm = pending && dyn_flags.b_imm;
		Bit32u imm = dyn_flags.imm;
		if (size<4) {
			if (is_signed) {
				if (size==1) ppc_extsb(HOST_R5, a); else ppc_extsh(HOST_R5, a);
				a = HOST_R5;
				if (b_imm) imm = size==1 ? (Bit32u)(Bit32s)(Bit8s)imm : (Bit32u)(Bit32s)(Bit16s)imm;
				else {
					if (size==1) ppc_extsb(HOST_R6, b); else ppc_extsh(HOST_R6, b);
					b = HOST_R6;
				}
			} else {
				if (!pending || !dyn_flags.a_clean) {
					ppc_rlwinm(HOST_R5, a, 0, 32-size*8, 31);
					a = HOST_R5;
				}
				if (b_imm) imm &= size==1 ? 0xFF : 0xFFFF;
				else {
					ppc_rlwinm(HOST_R6, b, 0, 32-size*8, 31);
					b = HOST_R6;
				}
			}
		}
		if (b_imm) {
			if (!is_signed && imm<=0xFFFF) {
				IMM_OP(10, 0, a, imm);                                  // cmplwi
				return true;
			}
			if ((is_signed || cond==BR_Z) && (Bit32s)(Bit16s)imm==(Bit32s)imm) {
				IMM_OP(11, 0, a, imm);                                  // cmpwi
				return true;
			}
			ppc_li(HOST_R6, imm);
			b = HOST_R6;
		}
		EXT_OP(0, a, b, is_signed ? 0 : 32, 0);                         // cmpw/cmplw
		return true;
	}
	if (cond==BR_B && kind!=FUSE_BIT) {
		if (kind!=FUSE_ADD) return false;
		if (test) return true;
		HostReg b = HOST_R25;	// carry: the result is below an operand
		if (size<4) {
			ppc_rlwinm(HOST_R5, a, 0, 32-size*8, 31);
			ppc_rlwinm(HOST_R6, b, 0, 32-size*8, 31);
			a = HOST_R5;
			b = HOST_R6;
		}
		EXT_OP(0, a, b, 32, 0);                                         // cmplw
		return true;
	}
	if (cond==BR_BE) {
		if (kind!=FUSE_LOGIC) return false;
		bi = EQ;	// there is no carry
		bo = negated ? 4 : 12;
	} else if ((cond==BR_L || cond==BR_LE) && kind!=FUSE_LOGIC) return false;	// overflow
	if (test) return true;
	if (kind==FUSE_SUB && !(pending && dyn_flags.only_result)) {	// the sign of the difference
		if (pending && dyn_flags.b_imm) ppc_addi(HOST_R5, a, 0u-dyn_flags.imm);
		else ppc_sub(HOST_R5, a, pending ? dyn_flags.b : HOST_R25);
		a = HOST_R5;
	}
	if (size==1) {
		ppc_extsb(HOST_R5, a);
		a = HOST_R5;
	} else if (size==2) {
		ppc_extsh(HOST_R5, a);
		a = HOST_R5;
	}
	IMM_OP(11, 0, a, 0);                                                // cmpwi a,0
	return true;
}

// a conditional jump with flags that are known
static bool direct_branch(void) {
	Bitu bo = 0,bi = 0;
	if (dyn_flags.state!=FLAGS_IN_REGISTERS && dyn_flags.state!=FLAGS_PENDING) return false;
	if (!direct_find_jcc() || !direct_compare(jcc.type, bo, bi, true)) return false;
	for (Bitu i=0;i<jcc.len;i++) decode_fetchb();
	mir_load_all();
	dyn_reduce_cycles();
	direct_compare(jcc.type, bo, bi, false);
	const bool loop = jcc.offset<0;
	if (loop) bo ^= 8;	// the other way round
	IMM_OP(16, bo, bi, 0);                                              // bc
	const Bit8u* branch = mir_note_branch(cache.pos-4);
	const Bitu eip = decode.code-decode.code_start;
	const auto flags = dyn_flags;
	for (Bitu i=0;i<2;i++) {
		// the loop goes on without a jump here
		const Bitu way = loop ? 1-i : i;
		if (i) gen_fill_branch(branch);
		dyn_flags = flags;
		if (flags.state==FLAGS_PENDING) {
			// inc and dec leave the carry where it is
			const FlagsNeeded needed = jcc.needed[way];
			if (needed==FLAGS_ALL || (needed==FLAGS_CARRY && flags.kind!=FUSE_INCDEC)) direct_make_pending();
			else dyn_flags.state = FLAGS_UNKNOWN;
		}
		gen_add_direct_word(&reg_eip, (Bit32u)(way ? eip+jcc.offset : eip), decode.big_op);
		gen_jmp_ptr(&decode.block->link[way].to);
	}
	dyn_closeblock();
	return true;
}

/*
	A conditional jump at the start of a block: the flags come from the block
	before, so nothing is known about them. But nearly always it is the same block,
	and it has just run. So compare for the kind of flags that are there now, and
	look at the kind first; if it is another one, use the decoder's way.
*/
static bool direct_guess_branch(void) {
	if (dyn_flags.state!=FLAGS_UNKNOWN || decode.op_start!=decode.code_start || !direct_find_jcc()) return false;
	const Bitu type = lflags.type;
	const bool incdec = type>=t_INCb && type<=t_DECd;
	dyn_flags.state = FLAGS_IN_REGISTERS;
	dyn_flags.type = type;
	dyn_flags.kind = incdec ? FUSE_INCDEC : flag_code_kind(type);
	dyn_flags.size = incdec ? (Bitu)1<<((type-t_INCb)%3) : flag_code_size(type);
	Bitu bo = 0,bi = 0;
	const bool possible = direct_compare(jcc.type, bo, bi, true);
	const auto flags = dyn_flags;
	dyn_flags.state = FLAGS_UNKNOWN;
	if (!possible) return false;
	for (Bitu i=0;i<jcc.len;i++) decode_fetchb();
	mir_load_all();
	dyn_reduce_cycles();
	if (incdec) {
		ppc_rlwinm(HOST_R5, HOST_R28, 24, 26, 31);
		IMM_OP(11, 0, HOST_R5, type);                                   // cmpwi r5,type
	} else IMM_OP(11, 0, HOST_R28, type);                               // cmpwi r28,type
	IMM_OP(16, 6, 2, 0);                                                // bne- other
	const Bit8u* other = mir_note_branch(cache.pos-4);
	dyn_flags = flags;
	direct_compare(jcc.type, bo, bi, false);
	IMM_OP(16, bo, bi, 0);                                              // bc
	const Bit8u* branch = mir_note_branch(cache.pos-4);
	dyn_flags.state = FLAGS_UNKNOWN;
	const Bitu eip = decode.code-decode.code_start;
	Bit32u ways[2];
	for (Bitu way=0;way<2;way++) {
		if (way) gen_fill_branch(branch);
		ways[way] = ppc_addr32(cache.pos);
		gen_add_direct_word(&reg_eip, (Bit32u)(way ? eip+jcc.offset : eip), decode.big_op);
		gen_jmp_ptr(&decode.block->link[way].to);
	}
	gen_fill_branch(other);
	direct_flags_to_memory();
	dyn_branchflag_to_reg(jcc.type);
	mir_load_all();
	IMM_OP(11, 0, FC_RETOP, 0);                                         // cmpwi r3,0
	IMM_OP(16, 12, 2, 8);                                               // beq over the next one
	gen_jump_code(ways[1]);
	gen_jump_code(ways[0]);
	mir_unreachable();
	dyn_flags.state = FLAGS_UNKNOWN;
	dyn_closeblock();
	return true;
}

enum { ALU_ADD, ALU_OR, ALU_ADC, ALU_SBB, ALU_AND, ALU_SUB, ALU_XOR, ALU_CMP, ALU_TEST };

// d = a op b (or imm)
static void direct_alu_op(int op,HostReg d,HostReg a,HostReg b,bool b_imm,Bit32u imm) {
	switch (op) {
	case ALU_ADD: if (b_imm) ppc_addi(d, a, imm); else ppc_add(d, a, b); break;
	case ALU_SUB: if (b_imm) ppc_addi(d, a, 0u-imm); else ppc_sub(d, a, b); break;
	case ALU_AND: case ALU_TEST: if (b_imm) ppc_andi(d, a, imm); else ppc_and(d, a, b); break;
	case ALU_OR: if (b_imm) ppc_ori(d, a, imm, false); else ppc_or(d, a, b); break;
	case ALU_XOR: if (b_imm) ppc_ori(d, a, imm, true); else ppc_xor(d, a, b); break;
	}
}

// Can adc and sbb take the carry from the registers?
static bool direct_has_carry(void) {
	return dyn_flags.state==FLAGS_IN_REGISTERS &&
		(dyn_flags.kind==FUSE_LOGIC || dyn_flags.kind==FUSE_CARRY || dyn_flags.kind==FUSE_ADD || dyn_flags.kind==FUSE_SUB);
}

// carry of an addition or subtraction to r5: both times r24 is below r25
static void direct_carry(void) {
	if (dyn_flags.kind==FUSE_CARRY) {
		ppc_rlwinm(HOST_R5, HOST_R28, 15, 31, 31);
		return;
	}
	const Bitu first = 32-dyn_flags.size*8;	// there may be rubbish above the size
	ppc_rlwinm(HOST_R5, HOST_R24, 0, first, 31);
	ppc_rlwinm(HOST_R6, HOST_R25, 0, first, 31);
	ppc_sub(HOST_R5, HOST_R5, HOST_R6);
	cache_addd((30u<<26)|((Bit32u)HOST_R5<<21)|((Bit32u)HOST_R5<<16)|(1u<<11)|(31u<<6)|(1u<<5)); // rldicl r5,r5,1,63
}

// Is the next instruction jc or jnc?
static bool direct_carry_jump(void) {
	if (decode.page.index>=4096-6) return false;
	const Bit8u b = dyn_scan_byte(decode.code);
	return (b&0xFE)==0x72 || (b==0x0F && (dyn_scan_byte(decode.code+1)&0xFE)==0x82);
}

// The two-operand instructions. The first operand is general register dst or
// memory (dst<0), the second one is register src, memory (src<0) or imm.
static bool direct_alu(int op,Bitu size,int dst,int src,bool b_imm,Bit32u imm,Bitu left) {
	static const Bit8u types[] = { t_ADDb,t_ORb,t_ADCb,t_SBBb,t_ANDb,t_SUBb,t_XORb,t_CMPb,t_TESTb };
	const Bitu type = types[op]+(size==4 ? 2 : size-1);
	const bool carry = op==ALU_ADC || op==ALU_SBB;
	const bool compare = op==ALU_CMP || op==ALU_TEST;
	const int kind = op==ALU_ADD ? FUSE_ADD : op==ALU_SUB || op==ALU_CMP ? FUSE_SUB : FUSE_LOGIC;
	if (carry && !direct_has_carry()) return false;
	FlagPlan plan;
	bool only_carry = false,new_carry = false;	// for adc and sbb: what comes next reads the carry
	if (carry) {
		direct_accept();
		InvalidateFlags();
		const FlagsNeeded needed = direct_needed(decode.code);
		plan = needed==FLAGS_NONE ? PLAN_NONE : PLAN_REGISTERS;
		only_carry = needed==FLAGS_CARRY;
		new_carry = only_carry || direct_carry_jump();
	} else {
		direct_accept();
		plan = direct_plan(kind, left);
	}

	HostReg a,b = 0,ea = 0;
	bool a_clean = false;
	if (dst<0 || (src<0 && !b_imm)) ea = direct_ea();
	if (dst<0) {
		direct_read(ea, FC_OP1, size);
		a = FC_OP1;
		a_clean = true;
		if (!b_imm) b = direct_get((Bitu)src, size, FC_OP2);
	} else {
		if (!b_imm) {
			if (src<0) {
				direct_read(ea, FC_OP2, size);
				b = FC_OP2;
			} else b = direct_get((Bitu)src, size, FC_OP2);
		}
		a = direct_get((Bitu)dst, size, FC_OP1);
	}
	if (b_imm && ins.imm_host) {
		direct_imm(FC_OP2, imm);
		b = FC_OP2;
		b_imm = false;
	}
	const HostReg d = dst>=0 && size==4 ? HOST_MIR(dst) : FC_OP1;

	if (op==ALU_CMP) {
		if (plan==PLAN_JUMP || plan==PLAN_JUMP_RESULT) {
			direct_flags_pending(FUSE_SUB, size, type, a);
			dyn_flags.a_clean = a_clean;
			dyn_flags.b = b;
			dyn_flags.b_imm = b_imm;
			dyn_flags.imm = imm;
		} else if (plan==PLAN_REGISTERS) {
			ppc_mr(HOST_R24, a);
			if (b_imm) ppc_li(HOST_R25, imm); else ppc_mr(HOST_R25, b);
			direct_flags_type(FUSE_SUB, size, type);
		}
		return true;
	}
	if (op==ALU_TEST) {
		if (plan==PLAN_NONE) return true;
		HostReg res = plan==PLAN_REGISTERS ? HOST_R24 : FC_OP1;
		if (!b_imm && a==b) res = a;
		else direct_alu_op(op, res, a, b, b_imm, imm);
		if (plan==PLAN_REGISTERS) {
			ppc_mr(HOST_R24, res);
			direct_flags_type(FUSE_LOGIC, size, type);
		} else direct_flags_pending(FUSE_LOGIC, size, type, res);
		return true;
	}
	if (carry) {
		const bool any = dyn_flags.kind!=FUSE_LOGIC;
		if (any) direct_carry();
		if (new_carry) {
			// with the numbers cut to their size, the bit above the result is the carry
			const Bitu first = 32-size*8;
			if (b_imm) ppc_li(HOST_R0, imm);
			ppc_rlwinm(HOST_R0, b_imm ? HOST_R0 : b, 0, first, 31);
			ppc_rlwinm(HOST_R6, a, 0, first, 31);
			if (!only_carry) {
				ppc_mr(HOST_R24, a);
				ppc_mr(HOST_R25, HOST_R0);
			}
			direct_flags_type(FUSE_NONE, size, type);
			if (any && !only_carry) ppc_rlwimi(HOST_R28, HOST_R5, 16, 15, 15);
			if (op==ALU_ADC) ppc_add(HOST_R6, HOST_R6, HOST_R0);
			else ppc_sub(HOST_R6, HOST_R6, HOST_R0);
			if (any) {
				if (op==ALU_ADC) ppc_add(HOST_R6, HOST_R6, HOST_R5);
				else ppc_sub(HOST_R6, HOST_R6, HOST_R5);
			}
			ppc_mr(d, HOST_R6);
			if (size==4) cache_addd((30u<<26)|((Bit32u)HOST_R6<<21)|((Bit32u)HOST_R6<<16)|(0u<<11)|(32u&31)<<6|(1u<<5)|(1u<<1)); // rldicl r6,r6,32,32
			direct_new_carry(HOST_R6, size==4 ? 0 : size*8);
		} else if (plan==PLAN_REGISTERS) {
			ppc_mr(HOST_R24, a);
			if (b_imm) ppc_li(HOST_R25, imm); else ppc_mr(HOST_R25, b);
			direct_flags_type(FUSE_NONE, size, type);
			if (any) ppc_rlwimi(HOST_R28, HOST_R5, 16, 15, 15);
		}
		if (!new_carry) {
			direct_alu_op(op==ALU_ADC ? ALU_ADD : ALU_SUB, d, a, b, b_imm, imm);
			if (any) {
				if (op==ALU_ADC) ppc_add(d, d, HOST_R5);
				else ppc_sub(d, d, HOST_R5);
			}
		}
	} else {
		// after a write to memory r3 may be gone
		const bool keep = plan==PLAN_REGISTERS || (dst<0 && plan!=PLAN_NONE) || (plan==PLAN_JUMP && kind!=FUSE_LOGIC);
		if (keep && kind==FUSE_SUB) {
			ppc_mr(HOST_R24, a);
			if (b_imm) ppc_li(HOST_R25, imm); else ppc_mr(HOST_R25, b);
		} else if (keep && kind==FUSE_ADD) ppc_mr(HOST_R25, a);
		if (!b_imm && a==b && (op==ALU_XOR || op==ALU_SUB)) ppc_li(d, 0);
		else direct_alu_op(op, d, a, b, b_imm, imm);
		if (keep) {
			if (kind!=FUSE_SUB) ppc_mr(HOST_R24, d);
			direct_flags_type(kind, size, type);
		} else if (plan!=PLAN_NONE) {
			direct_flags_pending(kind, size, type, d);
			dyn_flags.only_result = plan==PLAN_JUMP_RESULT;
		}
	}
	if (dst<0) direct_write(ea, d, size);
	else if (size==4) mir_written(dst);
	else direct_put((Bitu)dst, size, d);
	return true;
}

// inc, dec, neg, not
static bool direct_single(SingleOps op,Bitu size,int dst,Bitu left) {
	const Bitu add = size==4 ? 2 : size-1;
	direct_accept();
	FlagPlan plan = PLAN_NONE;
	const bool incdec = op==SOP_INC || op==SOP_DEC;
	if (incdec) {
		const FlagsNeeded needed = direct_needed(decode.code);
		if (needed==FLAGS_NONE) InvalidateFlags();
		else {
			mf_functions_num = 0;	// the carry of the instruction before may be needed
			if (needed==FLAGS_ALL) {
				plan = PLAN_REGISTERS;
				if (left && direct_find_jcc()) {
					const int cond = jcc.type & ~1;
					if (cond==BR_Z || cond==BR_S) plan = PLAN_JUMP;
				}
			}
		}
	} else if (op==SOP_NEG) plan = direct_plan(FUSE_NONE, left);
	HostReg ea = 0,a;
	if (dst<0) {
		ea = direct_ea();
		direct_read(ea, FC_OP1, size);
		a = FC_OP1;
	} else a = direct_get((Bitu)dst, size, FC_OP1);
	const HostReg d = dst>=0 && size==4 ? HOST_MIR(dst) : FC_OP1;
	if (plan!=PLAN_NONE && dst<0) plan = PLAN_REGISTERS;
	if (op==SOP_NEG && (plan==PLAN_REGISTERS || plan==PLAN_JUMP)) {
		ppc_mr(HOST_R24, a);
		direct_flags_type(plan==PLAN_JUMP ? FUSE_RESULT : FUSE_NONE, size, t_NEGb+add);
		dyn_flags.a = d;
	}
	switch (op) {
	case SOP_INC: IMM_OP(14, d, a, 1); break;
	case SOP_DEC: IMM_OP(14, d, a, -1); break;
	case SOP_NEG: EXT_OP(d, a, 0, 104, 0); break;                       // neg
	case SOP_NOT: EXT_OP(a, d, a, 124, 0); break;                       // nor
	}
	if (incdec) {
		const Bitu type = (op==SOP_INC ? t_INCb : t_DECb)+add;
		if (plan==PLAN_REGISTERS) {
			ppc_mr(HOST_R26, d);
			direct_flags_type(FUSE_INCDEC, size, type);
		} else if (plan==PLAN_JUMP) direct_flags_pending(FUSE_INCDEC, size, type, d);
	} else if (plan==PLAN_JUMP_RESULT) {
		direct_flags_pending(FUSE_LOGIC, size, 0, d);
		dyn_flags.only_result = true;
	}
	if (dst<0) direct_write(ea, d, size);
	else if (size==4) mir_written(dst);
	else direct_put((Bitu)dst, size, d);
	return true;
}

// shifts and rotations; count<0: by cl
static bool direct_shift(Bitu op,Bitu size,int dst,int count,Bitu left) {
	if (op==SHIFT_SAL) op = SHIFT_SHL;
	if (op==SHIFT_RCR && count==1 && size==4 && dst>=0 && direct_has_carry() && direct_needed(decode.code+ins.len)==FLAGS_NONE) {
		// average of two numbers
		direct_accept();
		InvalidateFlags();
		const HostReg d = mir_use(dst);
		if (dyn_flags.kind!=FUSE_LOGIC) direct_carry();
		ppc_rlwinm(d, d, 31, 1, 31);
		if (dyn_flags.kind!=FUSE_LOGIC) ppc_rlwimi(d, HOST_R5, 31, 0, 0);
		mir_written(dst);
		return true;
	}
	if (op==SHIFT_RCL || op==SHIFT_RCR) return false;
	if (count>=0) {
		count &= 31;
		if (!count) return false;
	} else if (size!=4) return false;
	const bool rotate = op==SHIFT_ROL || op==SHIFT_ROR;
	if (rotate) {
		if (size<4) count &= (int)(size*8-1);
		if (count==0) return false;
	} else if (count>=(int)(size*8)) return false;
	FlagPlan plan = PLAN_NONE;
	bool maybe = false;	// a shift by 0 keeps the flags
	bool live = false;	// a rotation with flags that are read later
	if (!rotate && count<0 && direct_needed(decode.code+ins.len)!=FLAGS_NONE) {
		direct_accept();
		mf_functions_num = 0;
		maybe = true;
	} else if (rotate || count<0) {
		if (direct_needed(decode.code+ins.len)!=FLAGS_NONE) {
			// only the carry and the overflow change
			if (size!=4 || count<0) return false;
			live = true;
			direct_accept();
			mf_functions_num = 0;
		} else {
			direct_accept();
			InvalidateFlags();
		}
	} else {
		direct_accept();
		plan = direct_plan(FUSE_NONE, left);
		if (dst<0 && plan!=PLAN_NONE) plan = PLAN_REGISTERS;
	}
	HostReg ea = 0,a;
	if (dst<0) {
		ea = direct_ea();
		direct_read(ea, FC_OP1, size);
		a = FC_OP1;
	} else a = direct_get((Bitu)dst, size, FC_OP1);
	const HostReg d = dst>=0 && size==4 ? HOST_MIR(dst) : FC_OP1;
	const Bitu type = (op==SHIFT_SHL ? t_SHLb : op==SHIFT_SHR ? t_SHRb : t_SARb)+(size==4 ? 2 : size-1);
	if (plan==PLAN_REGISTERS || plan==PLAN_JUMP) {
		ppc_mr(HOST_R24, a);
		ppc_li(HOST_R25, (Bit32u)count);
		direct_flags_type(plan==PLAN_JUMP ? FUSE_RESULT : FUSE_NONE, size, type);
		dyn_flags.a = d;
	}
	const Bitu bits = size*8;
	if (count<0) {
		if (ins.imm_host) {
			direct_imm(HOST_R5, 0);
			ppc_rlwinm(HOST_R0, HOST_R5, 0, 27, 31);
		} else ppc_rlwinm(HOST_R0, mir_use(DRC_REG_ECX), 0, 27, 31);
		if (op==SHIFT_ROR) EXT_OP(HOST_R0, HOST_R0, 0, 104, 0);         // neg r0,r0
		if (maybe) {
			IMM_OP(11, 0, HOST_R0, 0);                                  // cmpwi r0,0
			IMM_OP(16, 12, 2, 16);                                      // beq over the next three
			EXT_OP(a, HOST_R24, a, 444, 0);                             // mr r24,a
			EXT_OP(HOST_R0, HOST_R25, HOST_R0, 444, 0);                 // mr r25,r0
			IMM_OP(14, HOST_R28, 0, type);                              // li r28,type
			dyn_flags.state = FLAGS_UNKNOWN;
		}
		switch (op) {
		case SHIFT_SHL: EXT_OP(a, d, HOST_R0, 24, 0); break;            // slw
		case SHIFT_SHR: EXT_OP(a, d, HOST_R0, 536, 0); break;           // srw
		case SHIFT_SAR: EXT_OP(a, d, HOST_R0, 792, 0); break;           // sraw
		default: RLW_OP(23, a, d, HOST_R0, 0, 31, 0); break;            // rlwnm
		}
	} else switch (op) {
	case SHIFT_SHL: ppc_rlwinm(d, a, count, 0, 31-count); break;
	case SHIFT_SHR: ppc_rlwinm(d, a, 32-count, 32-bits+count, 31); break;
	case SHIFT_SAR:
		if (size==1) ppc_extsb(FC_OP1, a);
		if (size==2) ppc_extsh(FC_OP1, a);
		EXT_OP(size==4 ? a : FC_OP1, d, count, 824, 0);                 // srawi
		break;
	default: {
		const Bitu rot = op==SHIFT_ROL ? count : bits-count;	// to the left
		if (size==4) ppc_rlwinm(d, a, rot, 0, 31);
		else {
			// two copies next to each other
			ppc_rlwinm(HOST_R0, a, 0, 32-bits, 31);
			ppc_rlwimi(HOST_R0, HOST_R0, bits, 32-2*bits, 31-bits);
			ppc_rlwinm(d, HOST_R0, 32-(bits-rot), 32-bits, 31);
		}
	}
	}
	if (live) {
		ppc_rlwinm(HOST_R5, d, 1, 0, 31);
		ppc_xor(HOST_R5, HOST_R5, d);	// the two upper bits differ: bit 31, the outer bits differ: bit 0
		direct_new_carry(d, op==SHIFT_ROL ? 0 : 31);
		direct_new_overflow(HOST_R5, op==SHIFT_ROL ? 0 : 31);
	}
	if (plan==PLAN_JUMP_RESULT) {
		direct_flags_pending(FUSE_LOGIC, size, 0, d);
		dyn_flags.only_result = true;
	}
	if (dst<0) direct_write(ea, d, size);
	else if (size==4) mir_written(dst);
	else direct_put((Bitu)dst, size, d);
	return true;
}

static void direct_push(HostReg val) {
	const HostReg esp = mir_use(DRC_REG_ESP);
	direct_write(gen_flat_address(HOST_R7, esp, (Bit32u)-4), val, 4);
	IMM_OP(14, esp, esp, -4);
	mir_written(DRC_REG_ESP);
}

// pushad, popad: one look at the TLB for all eight
static void direct_all(bool push) {
	mir_load_all();	// the state after the rare case: everything is loaded again
	const HostReg esp = HOST_MIR(DRC_REG_ESP);
	ppc_mr(HOST_R7, gen_flat_address(HOST_R7, esp, push ? (Bit32u)-32 : 0));
	gen_host_address(HOST_R7, 32, push);
	for (int i=7;i>=0;i--) {
		if (push) gen_guest_store(HOST_MIR(i), 4);
		else if (i!=DRC_REG_ESP) gen_guest_load(HOST_MIR(i), 4);
		if (i) IMM_OP(14, HOST_R9, HOST_R9, 4);                         // addi r9,r9,4
	}
	IMM_OP(14, esp, esp, push ? -32 : 32);
	slow_path_done(push ? SLOW_PUSHA : SLOW_POPA, HOST_R7, FC_OP1, 4);
	for (int i=0;i<8;i++) if (!push || i==DRC_REG_ESP) mir_written(i);
}

// bt, bts, btr, btc; the bit number is in register src or imm (src<0)
static bool direct_bit(Bitu op,int dst,int src,Bitu n,Bitu left) {
	if (ins.size!=4 || (dst<0 && !ins.ad32)) return false;
	const PhysPt end = decode.code+ins.len;
	bool jump = false, live = false;
	if (direct_needed(end)!=FLAGS_NONE) {
		// the carry is new and the other flags stay
		decode.code += ins.len;
		decode.page.index += ins.len;
		jump = direct_find_jcc() && (jcc.type & ~1)==BR_B && jcc.needed[0]==FLAGS_NONE && jcc.needed[1]==FLAGS_NONE;
		decode.code -= ins.len;
		decode.page.index -= ins.len;
		if (dst<0) jump = false;
		live = !jump;
	}
	direct_accept();
	mf_functions_num = 0;
	HostReg d = FC_OP1, ea = 0;
	if (dst<0) {
		ea = direct_ea();
		if (src>=0) {
			// the bit can be anywhere in memory
			EXT_OP(mir_use(src), HOST_R0, 5, 824, 0);                   // srawi r0,src,5
			ppc_rlwinm(HOST_R0, HOST_R0, 2, 0, 29);
			ppc_add(FC_ADDR, ea, HOST_R0);
			ea = FC_ADDR;
		}
		direct_read(ea, d, 4);
	} else d = mir_use(dst);
	n &= 31;
	if (live) {
		if (src>=0) {
			ppc_rlwinm(HOST_R0, mir_use(src), 0, 27, 31);
			EXT_OP(d, HOST_R5, HOST_R0, 536, 0);                        // srw r5,d,r0
			direct_new_carry(HOST_R5, 0);
		} else direct_new_carry(d, n);
	}
	if (src>=0) {
		ppc_rlwinm(HOST_R0, mir_use(src), 0, 27, 31);
		if (jump) EXT_OP(d, FC_OP1, HOST_R0, 536, 0);                   // srw r3,d,r0
		if (op) {
			ppc_li(HOST_R4, 1);
			EXT_OP(HOST_R4, HOST_R4, HOST_R0, 24, 0);                   // slw r4,r4,r0
		}
		if (jump) ppc_rlwinm(FC_OP1, FC_OP1, 0, 31, 31);
		switch (op) {
		case 1: ppc_or(d, d, HOST_R4); break;
		case 2: EXT_OP(d, d, HOST_R4, 60, 0); break;                    // andc
		case 3: ppc_xor(d, d, HOST_R4); break;
		}
	} else {
		if (jump) ppc_rlwinm(FC_OP1, d, (32-n)&31, 31, 31);
		switch (op) {
		case 1: ppc_ori(d, d, 1u<<n, false); break;
		case 2: ppc_andi(d, d, ~(1u<<n)); break;
		case 3: ppc_ori(d, d, 1u<<n, true); break;
		}
	}
	if (op && dst<0) direct_write(ea, d, 4);
	else if (op) mir_written(dst);
	if (jump) {
		direct_flags_pending(FUSE_BIT, 4, 0, FC_OP1);
		dyn_flags.only_result = true;
	}
	return true;
}

// flags of a multiplication: does r4 (signed), or edx (unsigned), need the upper half?
static void direct_product_flags(bool is_signed) {
	Bitu bit = 5;
	if (is_signed) {
		EXT_OP(HOST_R4, HOST_R5, 0, 986, 0);                            // extsw r5,r4
		ppc_xor(HOST_R5, HOST_R5, HOST_R4);
		EXT_OP(HOST_R5, HOST_R5, 0, 58, 0);                             // cntlzd r5,r5
		bit = 6;
	} else EXT_OP(HOST_MIR(DRC_REG_EDX), HOST_R5, 0, 26, 0);            // cntlzw r5,edx
	IMM_OP(26, HOST_R5, HOST_R5, 1<<bit);                               // xori
	direct_new_carry(HOST_R5, bit);
	direct_new_overflow(HOST_R5, bit);
}

/*
	A loop that copies words: a function copies all but the last one, the
	normal code does the rest and also everything the function cannot reach.
*/
static Bit32u dynrec_copy_words(Bit32u src,Bit32u dst,Bit32u count,Bit32s cycles) {
	Bit32u most = cycles/6, done = 0;
	if (count && most>count-1) most = count-1;
	while (done<most) {
		const HostPt from = read_page(src), to = get_tlb_write(dst);
		if (!from || !to) break;
		Bit32u n = most-done;
		if (n>(4096-(src&4095))/4) n = (4096-(src&4095))/4;
		if (n>(4096-(dst&4095))/4) n = (4096-(dst&4095))/4;
		if (!n) break;
		copy_words(to+dst,from+src,n);
		done += n;
		src += n*4;
		dst += n*4;
	}
	return done;
}

static void direct_copy_loop(void) {
	if (!dyn_flat || !dyn_linear || dyn_base || decode.op_start!=decode.code_start || decode.page.index>4096-13) return;
	Bit8u c[13];
	for (Bitu i=0;i<13;i++) c[i] = mem_readb(decode.code+i);
	const Bitu reg = (c[1]>>3)&7;
	if (reg==DRC_REG_ECX || reg==DRC_REG_ESI || reg==DRC_REG_EDI) return;
	// mov reg,[esi]; add esi,4; mov [edi],reg; add edi,4; dec ecx; jnz start
	const Bit8u loop[13] = { 0x8B,(Bit8u)(reg<<3|6),0x83,0xC6,4,0x89,(Bit8u)(reg<<3|7),0x83,0xC7,4,0x49,0x75,0xF3 };
	if (memcmp(c,loop,13)) return;
	const HostReg esi = mir_use(DRC_REG_ESI), edi = mir_use(DRC_REG_EDI), ecx = mir_use(DRC_REG_ECX), cycles = mir_use(MIR_CYCLES);
	gen_load_param_reg(esi,0);
	gen_load_param_reg(edi,1);
	gen_load_param_reg(ecx,2);
	EXT_OP(cycles, HOST_R6, 0, 986, 0);                                 // extsw r6,cycles
	gen_call_code((void*)&dynrec_copy_words);
	ppc_rlwinm(HOST_R4, HOST_R3, 2, 0, 29);
	ppc_add(esi, esi, HOST_R4);
	ppc_add(edi, edi, HOST_R4);
	ppc_sub(ecx, ecx, HOST_R3);
	IMM_OP(7, HOST_R4, HOST_R3, 6);                                     // mulli r4,r3,6
	ppc_sub(cycles, cycles, HOST_R4);
	mir_written(DRC_REG_ESI);
	mir_written(DRC_REG_EDI);
	mir_written(DRC_REG_ECX);
	mir_written(MIR_CYCLES);
}

#include "ppc64be_pixel.h"
#include "ppc64be_x87.h"

static bool direct_set(int dst) {
	Bitu bo = 0,bi = 0;
	const BranchTypes type = (BranchTypes)(ins.op&15);
	if (dyn_flags.state!=FLAGS_IN_REGISTERS || !direct_compare(type, bo, bi, true)) return false;
	direct_accept();
	HostReg ea = 0;
	if (dst<0) ea = direct_ea();
	direct_compare(type, bo, bi, false);
	ppc_li(FC_OP1, 1);
	IMM_OP(16, bo, bi, 8);                                              // bc over the next one
	ppc_li(FC_OP1, 0);
	if (dst<0) direct_write(ea, FC_OP1, 1);
	else direct_put((Bitu)dst, 1, FC_OP1);
	return true;
}

static bool direct_mov(void) {
	const Bitu op = ins.op;
	const Bitu size = op<0x100 && (op<0xB0 || op>0xBF) && !(op&1) ? 1 : ins.size;
	switch (op) {
	case 0x88: case 0x89:
		direct_accept();
		if (ins.mod==3) {
			if (size==4) {
				ppc_mr(HOST_MIR(ins.rm), mir_use((int)ins.reg));
				mir_written((int)ins.rm);
			} else direct_put(ins.rm, size, direct_get(ins.reg, size, FC_OP1));
		} else {
			const HostReg ea = direct_ea();
			direct_write(ea, direct_get(ins.reg, size, FC_OP1), size);
		}
		return true;
	case 0x8A: case 0x8B: case 0xA0: case 0xA1: {
		direct_accept();
		const Bitu reg = op>=0xA0 ? (Bitu)DRC_REG_EAX : ins.reg;
		if (ins.mod==3) direct_put(reg, size, direct_get(ins.rm, size, FC_OP1));
		else {
			const HostReg ea = direct_ea();
			const HostReg d = size==4 ? HOST_MIR(reg) : FC_OP1;
			direct_read(ea, d, size);
			if (size==4) mir_written((int)reg);
			else direct_put(reg, size, d);
		}
		return true;
	}
	case 0xA2: case 0xA3: {
		direct_accept();
		const HostReg ea = direct_ea();
		direct_write(ea, mir_use(DRC_REG_EAX), size);
		return true;
	}
	case 0xC6: case 0xC7:
		if (ins.reg) return false;
		direct_accept();
		if (ins.mod==3) {
			if (size==4) {
				direct_imm(HOST_MIR(ins.rm), ins.imm);
				mir_written((int)ins.rm);
			} else {
				direct_imm(FC_OP1, ins.imm);
				direct_put(ins.rm, size, FC_OP1);
			}
		} else {
			const HostReg ea = direct_ea();
			direct_imm(FC_OP1, ins.imm);
			direct_write(ea, FC_OP1, size);
		}
		return true;
	case 0x1B6: case 0x1B7: case 0x1BE: case 0x1BF: {
		direct_accept();
		const Bitu from = op&1 ? 2 : 1;
		const bool sign = op>=0x1BE;
		const HostReg d = ins.size==4 ? HOST_MIR(ins.reg) : FC_OP1;
		HostReg s;
		if (ins.mod!=3) {
			const HostReg ea = direct_ea();
			direct_read(ea, d, from);
			s = d;
		} else if (from==1 && ins.rm>=4 && !sign) {
			ppc_rlwinm(d, mir_use((int)ins.rm-4), 24, 24, 31);
			s = d;
		} else {
			s = direct_get(ins.rm, from, FC_OP1);
			if (!sign) ppc_rlwinm(d, s, 0, 32-from*8, 31);
		}
		if (sign) {
			if (from==1) ppc_extsb(d, s); else ppc_extsh(d, s);
		}
		if (ins.size==4) mir_written((int)ins.reg);
		else direct_put(ins.reg, 2, d);
		return true;
	}
	default: // B0-BF
		direct_accept();
		if (op<0xB8) {
			direct_imm(FC_OP1, ins.imm);
			direct_put(op&7, 1, FC_OP1);
		} else if (size==4) {
			direct_imm(HOST_MIR(op&7), ins.imm);
			mir_written((int)(op&7));
		} else {
			direct_imm(FC_OP1, ins.imm);
			direct_put(op&7, 2, FC_OP1);
		}
		return true;
	}
}

// 0: the decoder does this instruction, 1: done, 2: done and the block ends
static int direct_translate(Bitu left) {
	const Bitu op = ins.op, size = ins.size;
	if (op<0x40) {
		const int alu = (int)(op>>3);
		const Bitu s = op&1 ? size : 1;
		const int rm = ins.mod==3 ? (int)ins.rm : -1;
		switch (op&7) {
		case 0: case 1: return direct_alu(alu, s, rm, (int)ins.reg, false, 0, left);
		case 2: case 3: return direct_alu(alu, s, (int)ins.reg, rm, false, 0, left);
		default: return direct_alu(alu, s, DRC_REG_EAX, 0, true, ins.imm, left);
		}
	}
	if (op<0x50) return direct_single(op<0x48 ? SOP_INC : SOP_DEC, size, (int)(op&7), left);
	const int rm = ins.mod==3 ? (int)ins.rm : -1;
	const Bitu s = op&1 ? size : 1;
	switch (op) {
	case 0x50: case 0x51: case 0x52: case 0x53: case 0x55: case 0x56: case 0x57:
		if (!dyn_flat || size!=4) return 0;
		direct_accept();
		direct_push(mir_use((int)(op&7)));
		return 1;
	case 0x58: case 0x59: case 0x5A: case 0x5B: case 0x5D: case 0x5E: case 0x5F: {
		if (!dyn_flat || size!=4) return 0;
		direct_accept();
		const HostReg esp = mir_use(DRC_REG_ESP);
		dyn_linear_read(gen_flat_address(FC_ADDR, esp, 0), HOST_MIR(op&7), 4, !dyn_base);
		IMM_OP(14, esp, esp, 4);
		mir_written(DRC_REG_ESP);
		mir_written((int)(op&7));
		return 1;
	}
	case 0x60: case 0x61:
		if (!dyn_flat || size!=4) return 0;
		direct_accept();
		direct_all(op==0x60);
		return 1;
	case 0x1A3: case 0x1AB: case 0x1B3: case 0x1BB: return direct_bit((op>>3)&3, rm, (int)ins.reg, 0, left);
	case 0x1BA: return ins.reg>=4 && direct_bit(ins.reg&3, rm, -1, ins.imm, left);
	case 0x68: case 0x6A:
		if (!dyn_flat || size!=4) return 0;
		direct_accept();
		ppc_li(FC_OP1, op==0x6A ? (Bit32u)(Bit32s)(Bit8s)ins.imm : ins.imm);
		direct_push(FC_OP1);
		return 1;
	case 0xC9: {
		if (!dyn_flat || size!=4) return 0;
		direct_accept();
		const HostReg ebp = mir_use(DRC_REG_EBP);
		dyn_linear_read(gen_flat_address(FC_ADDR, ebp, 0), FC_OP1, 4, !dyn_base);
		IMM_OP(14, HOST_MIR(DRC_REG_ESP), ebp, 4);
		ppc_mr(ebp, FC_OP1);
		mir_written(DRC_REG_ESP);
		mir_written(DRC_REG_EBP);
		return 1;
	}
	case 0xE8: {
		if (!dyn_flat || size!=4) return 0;
		direct_accept();
		const Bit32u end = (Bit32u)(decode.code-decode.code_start);
		const HostReg eip = mir_use(MIR_EIP);
		ppc_addi(FC_OP1, eip, end);
		direct_push(FC_OP1);
		ppc_addi(eip, eip, end+ins.imm);
		mir_written(MIR_EIP);
		dyn_reduce_cycles();
		gen_jmp_ptr(&decode.block->link[0].to);
		dyn_closeblock();
		return 2;
	}
	case 0xC3: {
		if (!dyn_flat || size!=4) return 0;
		direct_accept();
		const HostReg esp = mir_use(DRC_REG_ESP);
		dyn_linear_read(gen_flat_address(FC_ADDR, esp, 0), HOST_MIR(MIR_EIP), 4, !dyn_base);
		IMM_OP(14, esp, esp, 4);
		mir_written(DRC_REG_ESP);
		mir_written(MIR_EIP);
		dyn_reduce_cycles();
		dyn_return_indirect();
		dyn_closeblock();
		return 2;
	}
	case 0x80: case 0x81: case 0x82: case 0x83: {
		Bit32u imm = ins.imm;
		if (op==0x83) imm = (Bit32u)(Bit32s)(Bit8s)imm;
		return direct_alu((int)ins.reg, s, rm, 0, true, imm, left);
	}
	case 0x84: case 0x85: return direct_alu(ALU_TEST, s, rm, (int)ins.reg, false, 0, left);
	case 0xA8: case 0xA9: return direct_alu(ALU_TEST, s, DRC_REG_EAX, 0, true, ins.imm, left);
	case 0x86: case 0x87:
		if (rm<0) return 0;
		direct_accept();
		if (s==4) {
			ppc_mr(HOST_R3, mir_use(rm));
			ppc_mr(HOST_MIR(rm), mir_use((int)ins.reg));
			ppc_mr(HOST_MIR(ins.reg), HOST_R3);
			mir_written(rm);
			mir_written((int)ins.reg);
		} else {
			ppc_mr(HOST_R3, direct_get(ins.rm, s, HOST_R3));
			direct_put(ins.rm, s, direct_get(ins.reg, s, HOST_R4));
			direct_put(ins.reg, s, HOST_R3);
		}
		return 1;
	case 0x88: case 0x89: case 0x8A: case 0x8B: case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xC6: case 0xC7:
	case 0x1B6: case 0x1B7: case 0x1BE: case 0x1BF:
		return direct_mov();
	case 0x8D: {
		if (ins.mod==3) return 0;
		direct_accept();
		const HostReg ea = direct_ea(false);
		if (size==4) {
			ppc_mr(HOST_MIR(ins.reg), ea);
			mir_written((int)ins.reg);
		} else direct_put(ins.reg, 2, ea);
		return 1;
	}
	case 0x90: direct_accept(); return 1;
	case 0xF8: case 0xF9:
		direct_accept();
		mf_functions_num = 0;
		ppc_li(HOST_R5, op&1);
		direct_new_carry(HOST_R5, 0);
		return 1;
	case 0xFC: case 0xFD: {
		direct_accept();
		void* low = (Bit8u*)&reg_flags+sizeof(reg_flags)-4;
		gen_mov_word_to_reg(HOST_R5, low, true);
		if (op&1) ppc_ori(HOST_R5, HOST_R5, FLAG_DF, false);
		else ppc_andi(HOST_R5, HOST_R5, ~(Bit32u)FLAG_DF);
		gen_mov_word_from_reg(HOST_R5, low, true);
		gen_mov_direct_dword(&cpu.direction, op&1 ? (Bit32u)-1 : 1);
		return 1;
	}
	case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
		if (size!=4) return 0;
		direct_accept();
		ppc_mr(HOST_R3, mir_use(DRC_REG_EAX));
		ppc_mr(HOST_MIR(DRC_REG_EAX), mir_use((int)(op&7)));
		ppc_mr(HOST_MIR(op&7), HOST_R3);
		mir_written(DRC_REG_EAX);
		mir_written((int)(op&7));
		return 1;
	case 0x98:
		direct_accept();
		if (size==4) {
			ppc_extsh(HOST_MIR(DRC_REG_EAX), mir_use(DRC_REG_EAX));
			mir_written(DRC_REG_EAX);
		} else {
			ppc_extsb(HOST_R3, mir_use(DRC_REG_EAX));
			direct_put(DRC_REG_EAX, 2, HOST_R3);
		}
		return 1;
	case 0x99:
		direct_accept();
		if (size==4) {
			EXT_OP(mir_use(DRC_REG_EAX), HOST_MIR(DRC_REG_EDX), 31, 824, 0); // srawi
			mir_written(DRC_REG_EDX);
		} else {
			ppc_extsh(HOST_R3, mir_use(DRC_REG_EAX));
			EXT_OP(HOST_R3, HOST_R3, 15, 824, 0);
			direct_put(DRC_REG_EDX, 2, HOST_R3);
		}
		return 1;
	case 0xC0: case 0xC1: return direct_shift(ins.reg, s, rm, ins.imm_host ? -1 : (int)(ins.imm&31), left);
	case 0xD0: case 0xD1: return direct_shift(ins.reg, s, rm, 1, left);
	case 0xD3: return direct_shift(ins.reg, s, rm, -1, left);
	case 0x1A4: case 0x1AC: {
		const Bitu n = ins.imm&31;
		if (size!=4 || rm<0 || !n) return 0;
		const bool live = direct_needed(decode.code+ins.len)!=FLAGS_NONE;
		direct_accept();
		InvalidateFlags();
		const HostReg d = mir_use(rm), r = mir_use((int)ins.reg);
		if (live) {
			ppc_mr(HOST_R24, d);
			ppc_li(HOST_R25, n);
		}
		if (d==r) ppc_rlwinm(d, d, op==0x1A4 ? n : 32-n, 0, 31);
		else if (op==0x1A4) {
			ppc_rlwinm(d, d, n, 0, 31-n);
			ppc_rlwimi(d, r, n, 32-n, 31);
		} else {
			ppc_rlwinm(d, d, 32-n, n, 31);
			ppc_rlwimi(d, r, 32-n, 0, n-1);
		}
		if (live) {
			ppc_mr(HOST_R26, d);
			direct_flags_type(FUSE_NONE, 4, op==0x1A4 ? t_DSHLd : t_DSHRd);
		}
		mir_written(rm);
		return 1;
	}
	case 0x1A5: case 0x1AD: {
		if (size!=4 || rm<0) return 0;
		const bool live = direct_needed(decode.code+ins.len)!=FLAGS_NONE;
		direct_accept();
		if (live) mf_functions_num = 0;	// a shift by 0 keeps the flags
		else InvalidateFlags();
		const bool to_left = op==0x1A5;
		const HostReg d = mir_use(rm), r = mir_use((int)ins.reg);
		ppc_rlwinm(HOST_R0, mir_use(DRC_REG_ECX), 0, 27, 31);
		IMM_OP(8, HOST_R5, HOST_R0, 32);                                // subfic r5,r0,32
		EXT_OP(d, HOST_R3, HOST_R0, to_left ? 24 : 536, 0);             // slw/srw r3,d,r0
		EXT_OP(r, HOST_R4, HOST_R5, to_left ? 536 : 24, 0);             // srw/slw r4,r,r5; a count of 32 makes 0
		if (live) {
			ppc_or(HOST_R3, HOST_R3, HOST_R4);
			IMM_OP(11, 0, HOST_R0, 0);                                  // cmpwi r0,0
			IMM_OP(16, 12, 2, 20);                                      // beq over the next four
			EXT_OP(d, HOST_R24, d, 444, 0);                             // mr r24,d
			EXT_OP(HOST_R0, HOST_R25, HOST_R0, 444, 0);                 // mr r25,r0
			EXT_OP(HOST_R3, HOST_R26, HOST_R3, 444, 0);                 // mr r26,r3
			IMM_OP(14, HOST_R28, 0, to_left ? t_DSHLd : t_DSHRd);       // li r28,type
			dyn_flags.state = FLAGS_UNKNOWN;
			ppc_mr(d, HOST_R3);
		} else ppc_or(d, HOST_R3, HOST_R4);
		mir_written(rm);
		return 1;
	}
	case 0x69: case 0x6B: case 0x1AF: {
		const bool live = direct_needed(decode.code+ins.len)!=FLAGS_NONE;
		if (live && size!=4) return 0;
		direct_accept();
		if (live) mf_functions_num = 0;
		else InvalidateFlags();
		HostReg a;
		if (rm<0) {
			const HostReg ea = direct_ea();
			direct_read(ea, FC_OP1, size);
			a = FC_OP1;
		} else a = mir_use(rm);
		const HostReg d = size==4 ? HOST_MIR(ins.reg) : FC_OP1;
		if (live) {
			HostReg b = HOST_R4;
			if (op==0x1AF) b = mir_use((int)ins.reg);
			else ppc_li(HOST_R4, op==0x6B ? (Bit32u)(Bit32s)(Bit8s)ins.imm : ins.imm);
			EXT_OP(HOST_R4, a, b, 235, 0);                              // mullw r4,a,b
			direct_product_flags(true);
			ppc_mr(d, HOST_R4);
		} else if (op==0x1AF) EXT_OP(d, a, mir_use((int)ins.reg), 235, 0);      // mullw
		else {
			Bit32u imm = ins.imm;
			if (op==0x6B) imm = (Bit32u)(Bit32s)(Bit8s)imm;
			else if (size==2) imm = (Bit32u)(Bit32s)(Bit16s)imm;
			if ((Bit32s)(Bit16s)imm==(Bit32s)imm) IMM_OP(7, d, a, imm);  // mulli
			else {
				ppc_li(HOST_R4, imm);
				EXT_OP(d, a, HOST_R4, 235, 0);
			}
		}
		if (size==4) mir_written((int)ins.reg);
		else direct_put(ins.reg, 2, d);
		return 1;
	}
	case 0xF6: case 0xF7:
		switch (ins.reg) {
		case 0: return direct_alu(ALU_TEST, s, rm, 0, true, ins.imm, left);
		case 2: return direct_single(SOP_NOT, s, rm, left);
		case 3: return direct_single(SOP_NEG, s, rm, left);
		case 4: case 5: {
			if (s!=4) return 0;
			const bool live = direct_needed(decode.code+ins.len)!=FLAGS_NONE;
			direct_accept();
			if (live) mf_functions_num = 0;
			else InvalidateFlags();
			HostReg b;
			if (rm<0) {
				const HostReg ea = direct_ea();
				direct_read(ea, FC_OP1, 4);
				b = FC_OP1;
			} else b = mir_use(rm);
			const HostReg eax = mir_use(DRC_REG_EAX), edx = HOST_MIR(DRC_REG_EDX);
			if (ins.reg==5) {
				EXT_OP(HOST_R4, eax, b, 235, 0);                        // mullw r4,eax,b: all 64 bits
				cache_addd((30u<<26)|((Bit32u)HOST_R4<<21)|((Bit32u)edx<<16)|(1u<<5)|(1u<<1)); // rldicl edx,r4,32,32
			} else {
				EXT_OP(HOST_R4, eax, b, 235, 0);                        // mullw
				EXT_OP(edx, eax, b, 11, 0);                             // mulhwu
			}
			if (live) direct_product_flags(ins.reg==5);
			ppc_mr(eax, HOST_R4);
			mir_written(DRC_REG_EAX);
			mir_written(DRC_REG_EDX);
			return 1;
		}
		default: return 0;
		}
	case 0xFE: case 0xFF:
		if (ins.reg<2) return direct_single(ins.reg ? SOP_DEC : SOP_INC, s, rm, left);
		if (op==0xFF && ins.reg==6 && rm<0 && dyn_flat && size==4) {
			direct_accept();
			const HostReg ea = direct_ea();
			direct_read(ea, FC_OP1, 4);
			direct_push(FC_OP1);
			return 1;
		}
		return 0;
	}
	if (op>=0x190 && op<=0x19F) return direct_set(rm);
	return 0;
}

// Does the decoder's code for this instruction leave the flags alone?
static bool direct_keeps_flags(void) {
	const Bitu op = ins.op;
	switch (op) {
	case 0x68: case 0x6A: case 0x86: case 0x87: case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8D:
	case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xC2: case 0xC3: case 0xC6: case 0xC7: case 0xC9:
	case 0xA4: case 0xA5: case 0xAA: case 0xAB: case 0xAC: case 0xAD:
	case 0xE2: case 0xE8: case 0xE9: case 0xEB: case 0x1B6: case 0x1B7: case 0x1BE: case 0x1BF:
		return true;
	case 0xFF: return ins.modrm && (ins.reg==2 || ins.reg==4 || ins.reg==6);
	default: return (op>=0x50 && op<0x60) || (op>=0x90 && op<=0x99) || (op>=0xB0 && op<=0xBF) || (op>=0xD8 && op<=0xDF);
	}
}

// A conditional jump belongs to the block of the instruction that makes its flags
static bool dyn_wants_jump(void) {
	if (dyn_flags.state==FLAGS_PENDING) return true;
	if (dyn_flags.state!=FLAGS_IN_REGISTERS || decode.page.index>=4096-6) return false;
	const Bit8u b = mem_readb(decode.code);
	return (b>=0x70 && b<=0x7F) || (b==0x0F && (mem_readb(decode.code+1)&0xF0)==0x80);
}

static bool dyn_is_long(void) {
	return cache.pos-decode.block->cache.start>4096 || slow_paths_used>56 || fp_end;
}

static int dyn_direct(Bitu left) {
	direct_copy_loop();
	direct_pixel_loop();
	const bool known = direct_decode();
	if (known || ins.op!=0x200) {
		if ((ins.op>=0x70 && ins.op<=0x7F) || (ins.op>=0x180 && ins.op<=0x18F)) {
			fp_flush();
			if (ins.len<=2 && (direct_branch() || direct_guess_branch())) return 2;
		} else {
			dyn_settle_flags();
			if (ins.op>=0xD8 && ins.op<=0xDF) {
				if (known && dyn_flat && slow_paths_used<120) {
					if (fp_instruction()) return 1;
				} else fp_unknown();
			} else if ((known || ins.patched) && slow_paths_used<120) {
				const int done = direct_translate(left);
				if (done) return done;
			}
			if (decode.page.index+ins.len>4096) dyn_writes_unknown = true;
			else if (ins.modrm || (ins.op>=0xA2 && ins.op<=0xA3)) direct_note_write();
			ins.modrm = ins.modrm && known;
#ifdef DRC_BLOCK_LOG
			if (drc_block_log) fprintf(drc_block_log,"%s %u %x %x %x\n",direct_keeps_flags() ? "K" : "G",(unsigned)drc_blocks,(unsigned)ins.op,(unsigned)(ins.modrm ? ins.reg : 0),(unsigned)decode.code);
#endif
			if (direct_keeps_flags()) {
				fp_flush();
				return 0;
			}
		}
	}
	if (ins.op==0x200) {	// at the end of a page
		fp_unknown();
		dyn_writes_unknown = true;
	}
	fp_flush();
#ifdef DRC_BLOCK_LOG
	if (drc_block_log && ((ins.op>=0x70 && ins.op<=0x7F) || ins.op>=0x180)) fprintf(drc_block_log,"J %u %x %x %x\n",(unsigned)drc_blocks,(unsigned)ins.op,(unsigned)(dyn_flags.state*256+dyn_flags.kind),(unsigned)decode.code);
#endif
	direct_flags_to_memory();
	return 0;
}
