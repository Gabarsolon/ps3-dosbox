/*
	PowerPC backend: loops that draw one row or column of textured pixels.

	Such a loop makes an index from some bits of one or two counters, loads a byte
	of the texture, maybe leaves it out if it is 0, stores it and steps the
	counters:

	  mov eax,esi / mov edx,esi / shr eax,26 / and edx,0FC00h / shr edx,4
	  add eax,ebp / inc edi / add esi,ebx / mov al,[edx+eax] / dec ecx
	  mov [edi],al / jnz start

	Translated one instruction after the other, each pixel needs the cycles check,
	the check of the address, a look into the TLB and all values in the guest
	registers. The code made here goes in front of the normal code of the block and
	draws all pixels but the last one: the index has a known largest value, so one
	check of the texture is enough, and in a row one look into the TLB is enough up
	to the end of the page. Then the normal code follows; it also does everything
	that is not possible here. Registers that are only used inside of a round need
	no value: the normal code sets them again.
*/

struct PixelField { int reg; int shift; Bit32u mask; };	// (reg >> shift) & mask; shift<0: to the left
struct PixelValue {
	bool known;
	Bitu fields; PixelField field[3];
	Bitu invs; int inv[3];			// registers that the loop does not change
	Bit32u number;
};
enum { STEP_NONE, STEP_NUMBER, STEP_REG, STEP_MEMORY };

static struct {
	PixelValue value[8];			// of registers that are set in each round
	bool set[8],inv[8],counter[8];
	int step[8];					// STEP_*
	Bit32u by[8];					// number, register or address
	PixelValue from;
	int pixel;						// register of the loaded byte, or -1
	int to; Bit32u to_disp; bool to_late;	// address of the pixel, after the step?
	bool see_through;
	PhysPt store;					// the only instruction that is left out
	Bitu count;						// instructions in a round
	PhysPt end;
} pix;

static bool pixel_add(PixelValue &a,const PixelValue &b) {
	if (a.fields+b.fields>3 || a.invs+b.invs>3) return false;
	for (Bitu i=0;i<b.fields;i++) a.field[a.fields++] = b.field[i];
	for (Bitu i=0;i<b.invs;i++) a.inv[a.invs++] = b.inv[i];
	a.number += b.number;
	return true;
}

// a register as a part of an address
static bool pixel_part(PixelValue &a,int reg) {
	if (reg<0) return true;
	if (pix.set[reg]) return pix.value[reg].known && pixel_add(a, pix.value[reg]);
	if (pix.step[reg] || a.invs>=3) return false;
	pix.inv[reg] = true;
	a.inv[a.invs++] = reg;
	return true;
}

static bool pixel_step(int reg,int kind,Bit32u by) {
	if (pix.set[reg]) {
		if (kind!=STEP_NUMBER || !pix.value[reg].known) return false;
		pix.value[reg].number += by;
		return true;
	}
	if (pix.step[reg] || pix.inv[reg]) return false;
	pix.step[reg] = kind;
	pix.by[reg] = by;
	return true;
}

// one instruction of the loop. 0: not possible, 1: go on, 2: it was the last one
static int pixel_instruction(PhysPt start,bool &counted,PhysPt &skip_to) {
	const Bitu op = ins.op;
	const PhysPt next = decode.code+ins.len;
	if (ins.seg>=0 || !ins.ad32) return 0;
	const bool registers = ins.modrm && ins.mod==3;
	const int reg = (int)ins.reg,rm = (int)ins.rm;
	switch (op) {
	case 0x89: case 0x8B: {
		if (!registers || ins.size!=4) return 0;
		const int d = op==0x8B ? reg : rm,s = op==0x8B ? rm : reg;
		if (d==4 || s==4 || pix.step[d] || pix.inv[d] || pix.counter[d]) return 0;
		PixelValue v = PixelValue();
		if (pix.set[s]) v = pix.value[s];
		else {
			if (pix.step[s]) return 0;
			pix.counter[s] = true;
			v.known = true;
			v.fields = 1;
			v.field[0].reg = s;
			v.field[0].mask = 0xFFFFFFFF;
		}
		if (!v.known) return 0;
		pix.value[d] = v;
		pix.set[d] = true;
		return 1;
	}
	case 0x88: case 0x8A: {
		if (registers) {
			// mov dl,al
			const int d = op==0x8A ? reg : rm,s = op==0x8A ? rm : reg;
			if (d>3 || s>3 || !pix.set[d] || !pix.set[s]) return 0;
			PixelValue &a = pix.value[d],b = pix.value[s];
			if (!a.known || !b.known || a.invs || b.invs || a.number || b.number || a.fields!=1 || b.fields!=1) return 0;
			a.field[0].mask &= ~0xFFu;
			b.field[0].mask &= 0xFF;
			return pixel_add(a, b);
		}
		if (op==0x8A) {
			if (pix.pixel>=0 || reg>3 || ins.scale) return 0;
			if (pix.step[reg] || pix.inv[reg] || pix.counter[reg]) return 0;
			pix.from.known = true;
			pix.from.number = ins.disp;
			if (!pixel_part(pix.from, ins.base) || !pixel_part(pix.from, ins.index)) return 0;
			if (pix.inv[reg]) return 0;
			pix.pixel = reg;
			pix.set[reg] = true;
			pix.value[reg].known = false;
			return 1;
		}
		if (pix.pixel<0 || pix.to>=0 || reg!=pix.pixel || ins.index>=0 || ins.base<0 || pix.set[ins.base] || pix.inv[ins.base]) return 0;
		pix.to = ins.base;
		pix.to_disp = ins.disp;
		pix.to_late = pix.step[ins.base]!=STEP_NONE;
		if (skip_to && (skip_to!=next || pix.store!=decode.code)) return 0;
		return 1;
	}
	case 0x84:
		// test al,al / jz over the store
		if (!registers || reg!=rm || reg!=pix.pixel || skip_to || pix.to>=0) return 0;
		counted = false;
		skip_to = 1;
		return 1;
	case 0x74:
		if (skip_to!=1 || counted) return 0;
		skip_to = next+(Bit32s)(Bit8s)ins.code[1];
		pix.see_through = true;
		pix.store = next;
		return 1;
	case 0x75:
		return counted && pix.to>=0 && skip_to!=1 && next+(Bit32s)(Bit8s)ins.code[1]==start ? 2 : 0;
	case 0xC1: {
		if (!registers || ins.size!=4 || (reg!=4 && reg!=5) || !pix.set[rm]) return 0;
		PixelValue &v = pix.value[rm];
		const int n = ins.imm&31;
		if (!v.known || v.invs || v.number || !n) return 0;
		for (Bitu i=0;i<v.fields;i++) {
			PixelField &f = v.field[i];
			f.shift += reg==5 ? n : -n;
			if (f.shift>31 || f.shift<-31) return 0;
			f.mask = reg==5 ? f.mask>>n : f.mask<<n;
		}
		counted = false;
		return 1;
	}
	case 0x25: case 0x05: case 0x81: case 0x83: {
		const int d = op<0x80 ? 0 : rm,kind = op<0x80 ? (int)(op>>3) : reg;
		if (ins.size!=4 || (op>=0x80 && !registers) || d==4 || d==1) return 0;
		const Bit32u imm = op==0x83 ? (Bit32u)(Bit32s)(Bit8s)ins.imm : ins.imm;
		counted = false;
		if (kind==0 || kind==5) return pixel_step(d, STEP_NUMBER, kind ? 0u-imm : imm);
		if (kind!=4 || !pix.set[d]) return 0;
		PixelValue &v = pix.value[d];
		if (!v.known || v.invs || v.number) return 0;
		for (Bitu i=0;i<v.fields;i++) v.field[i].mask &= imm;
		return 1;
	}
	case 0x01: case 0x03: {
		if (ins.size!=4) return 0;
		counted = false;
		if (!registers) {
			// add esi,[number]
			if (op==0x01 || ins.base>=0 || ins.index>=0 || reg==4 || reg==1 || pix.set[reg]) return 0;
			if (ins.disp-0x100000>=mem_linear_limit-4) return 0;
			return pixel_step(reg, STEP_MEMORY, ins.disp);
		}
		const int d = op==0x03 ? reg : rm,s = op==0x03 ? rm : reg;
		if (d==4 || s==4 || d==1 || s==1 || d==s) return 0;
		if (pix.set[d]) return pix.value[d].known && pixel_part(pix.value[d], s);
		if (pix.set[s] || pix.step[s]) return 0;
		if (!pixel_step(d, STEP_REG, (Bit32u)s)) return 0;
		pix.inv[s] = true;
		return 1;
	}
	default:
		if (op>=0x40 && op<0x50) {
			const int d = (int)(op&7);
			if (ins.size!=4 || d==4) return 0;
			if (d==1) {
				if (op<0x48 || pix.step[1]) return 0;
				counted = true;
				pix.step[1] = STEP_NUMBER;
				return 1;
			}
			counted = false;
			return pixel_step(d, STEP_NUMBER, op<0x48 ? 1 : 0xFFFFFFFF);
		}
		return 0;
	}
}

static bool pixel_find(void) {
	pix = {};
	pix.pixel = pix.to = -1;
	const auto code = decode.code;
	const auto index = decode.page.index;
	bool counted = false,good = false;
	PhysPt skip_to = 0;
	while (pix.count<24) {
		// the jumps are not for direct_decode()
		const bool known = direct_decode();
		if (ins.op==0x74 || ins.op==0x75) {
			if (decode.page.index>4096-2 || (decode.page.invmap && (decode.page.invmap[decode.page.index] || decode.page.invmap[decode.page.index+1]))) break;
			ins.len = 2;
		} else if (!known) break;
		pix.count++;
		const int done = pixel_instruction(code, counted, skip_to);
		if (!done) break;
		decode.code += ins.len;
		decode.page.index += ins.len;
		if (done==2) {
			pix.end = decode.code;
			good = true;
			break;
		}
	}
	decode.code = code;
	decode.page.index = index;
	if (!good || pix.pixel<0 || pix.to<0 || pix.to==1 || !pix.step[pix.to] || !pix.from.fields) return false;
	if (pix.set[1] || pix.inv[1] || pix.counter[1] || pix.inv[pix.to]) return false;
	Bit32u most = 0;
	for (Bitu i=0;i<pix.from.fields;i++) {
		const Bit32u m = pix.from.field[i].mask;
		if (!m || m>0xFFFFF || ((m+(m&(0u-m))) & m)) return false;
		most += m;
	}
	const bool row = pix.step[pix.to]==STEP_NUMBER && pix.by[pix.to]==1;
	Bitu memory = 0;
	for (int r=0;r<8;r++) {
		// what a value was made of must stay the same in the whole round
		if ((pix.set[r] && (pix.step[r] || pix.inv[r] || pix.counter[r])) || (pix.step[r] && pix.inv[r])) return false;
		if (pix.step[r]==STEP_MEMORY) memory++;
	}
	return !memory || (row && memory<=2);
}

// a conditional jump to a place further on
static const Bit8u* pixel_jump(Bitu bo,Bitu bi) {
	IMM_OP(16, bo, bi, 0);
	return cache.pos-4;
}
static void pixel_here(const Bit8u* from) { ((Bit16u*)from)[1] = (Bit16u)((cache.pos-from)&0xFFFC); }

static void pixel_index(void) {
	for (Bitu i=0;i<pix.from.fields;i++) {
		const PixelField &f = pix.from.field[i];
		ppc_rlwinm(i ? HOST_R5 : HOST_R4, HOST_MIR(f.reg), (32-f.shift)&31, __builtin_clz(f.mask), 31-__builtin_ctz(f.mask));
		if (i) ppc_add(HOST_R4, HOST_R4, HOST_R5);
	}
}

// r3 pixel, r4 index, r5 temporary, r6 texture, r7 screen, r8 rounds, r9/r10 steps from memory or the TLB
static void direct_pixel_loop(void) {
	if (!dyn_flat || !dyn_linear || dyn_base || decode.op_start!=decode.code_start || decode.code!=decode.code_start) return;
#ifdef __linux__
	static const bool off = getenv("NOPIXEL")!=0;	// test builds
	if (off) return;
#endif
	if (!pixel_find()) return;
	if (dyn_scanned<pix.end) dyn_scanned = pix.end;
#ifdef DRC_BLOCK_LOG
	if (drc_block_log) fprintf(drc_block_log,"P %u %x %u %d\n",(unsigned)drc_blocks,(unsigned)decode.code_start,(unsigned)pix.count,(int)pix.see_through);
#endif
	const bool row = pix.step[pix.to]==STEP_NUMBER && pix.by[pix.to]==1;
	for (int r=0;r<8;r++) if (pix.step[r] || pix.inv[r] || pix.counter[r]) mir_use(r);
	const HostReg ecx = mir_use(DRC_REG_ECX),cycles = mir_use(MIR_CYCLES),to = HOST_MIR(pix.to);
	const Bit8u* out[8];
	Bitu outs = 0;
	dyn_keep_from = cache.pos;

	// the texture: first and last possible address
	Bit32u most = 0;
	for (Bitu i=0;i<pix.from.fields;i++) most += pix.from.field[i].mask;
	if (!pix.from.invs) ppc_li(HOST_R6, pix.from.number-0x100000);
	else {
		HostReg sum = HOST_MIR(pix.from.inv[0]);
		for (Bitu i=1;i<pix.from.invs;i++) {
			ppc_add(HOST_R6, sum, HOST_MIR(pix.from.inv[i]));
			sum = HOST_R6;
		}
		ppc_addi(HOST_R6, sum, pix.from.number-0x100000);
	}
	ppc_rlwinm(HOST_R6, HOST_R6, 0, 0, 31);
	ppc_addi(HOST_R5, HOST_R6, most);
	EXT_OP(0, HOST_R6, HOST_R30, 32, 0);                                // cmplw r6,limit
	out[outs++] = pixel_jump(4, 0);                                     // bge
	EXT_OP(0, HOST_R5, HOST_R30, 32, 0);
	out[outs++] = pixel_jump(4, 0);
	ppc_add(HOST_R6, HOST_R27, HOST_R6);

	// rounds: all but the last one, as long as cycles are left behind them
	IMM_OP(14, HOST_R8, ecx, -1);
	IMM_OP(14, HOST_R5, cycles, -1);
	ppc_li(HOST_R0, (Bit32u)(0x100000000ull/pix.count));
	ppc_rlwinm(HOST_R8, HOST_R8, 0, 0, 31);
	EXT_OP(HOST_R5, HOST_R5, HOST_R0, 11, 0);                           // mulhwu r5,r5,r0
	EXT_OP(0, HOST_R8, HOST_R5, 32, 0);
	IMM_OP(16, 4, 1, 8);                                                // ble over the next one
	ppc_rlwinm(HOST_R8, HOST_R5, 0, 0, 31);
	const Bit32u table = ppc_addr32(&paging.tlb.write[0]);
	Bit32u ahead = pix.to_disp;
	if (pix.to_late && pix.step[pix.to]==STEP_NUMBER) ahead += pix.by[pix.to];
	HostReg by_memory[8] = {};
	if (row) {
		// up to the end of the page
		ppc_addi(HOST_R7, to, ahead);
		ppc_rlwinm(HOST_R5, HOST_R7, 0, 20, 31);
		IMM_OP(8, HOST_R5, HOST_R5, 4096);                              // subfic
		EXT_OP(0, HOST_R8, HOST_R5, 32, 0);
		IMM_OP(16, 4, 1, 8);
		ppc_mr(HOST_R8, HOST_R5);
		HostReg next = HOST_R9;
		for (int r=0;r<8;r++) if (pix.step[r]==STEP_MEMORY) {
			// the pixels must not change the step
			ppc_rlwinm(HOST_R5, HOST_R7, 20, 12, 31);
			for (Bit32u at=0;at<4;at+=3) {
				if (at && !(((pix.by[r]+3)^pix.by[r])>>12)) break;
				ppc_li(HOST_R0, (pix.by[r]+at)>>12);
				EXT_OP(0, HOST_R5, HOST_R0, 32, 0);
				out[outs++] = pixel_jump(12, 2);                        // beq
			}
			ppc_li(HOST_R5, pix.by[r]-0x100000);
			EXT_OP(next, HOST_R27, HOST_R5, 534, 0);                    // lwbrx
			by_memory[r] = next;
			next = HOST_R10;
		}
		ppc_rlwinm(HOST_R5, HOST_R7, 22, 10, 29);
		IMM_OP(15, HOST_R5, HOST_R5, (table+0x8000u)>>16);
		IMM_OP(32, HOST_R5, HOST_R5, table);
		IMM_OP(11, 0, HOST_R5, 0);
		out[outs++] = pixel_jump(12, 2);
		ppc_add(HOST_R7, HOST_R7, HOST_R5);
		ppc_rlwinm(HOST_R7, HOST_R7, 0, 0, 31);
		IMM_OP(14, HOST_R7, HOST_R7, -1);
	} else ppc_li(HOST_R9, table);
	IMM_OP(10, 0, HOST_R8, 2);                                          // cmplwi r8,2
	out[outs++] = pixel_jump(12, 0);                                    // blt
	EXT_OP(HOST_R8, 9, 0, 467, 0);                                      // mtctr
	pixel_index();

	const Bit8u* top = cache.pos;
	const Bit8u* stop = 0;
	if (!row) {
		HostReg at = to;
		if (pix.to_late && pix.step[pix.to]==STEP_REG) {
			ppc_add(HOST_R7, to, HOST_MIR(pix.by[pix.to]));
			at = HOST_R7;
		}
		if (ahead) {
			ppc_addi(HOST_R7, at, ahead);
			at = HOST_R7;
		}
		ppc_rlwinm(HOST_R10, at, 22, 10, 29);
		EXT_OP(HOST_R3, HOST_R6, HOST_R4, 87, 0);                       // lbzx
		EXT_OP(HOST_R10, HOST_R9, HOST_R10, 23, 0);                     // lwzx
		ppc_mr(HOST_R7, at);
		IMM_OP(11, 0, HOST_R10, 0);
		stop = pixel_jump(12, 2);
		ppc_add(HOST_R7, HOST_R7, HOST_R10);
	} else EXT_OP(HOST_R3, HOST_R6, HOST_R4, 87, 0);
	for (int r=0;r<8;r++) {
		if (r==DRC_REG_ECX || (row && r==pix.to)) continue;
		const HostReg h = HOST_MIR(r);
		if (pix.step[r]==STEP_NUMBER) ppc_addi(h, h, pix.by[r]);
		else if (pix.step[r]==STEP_REG) ppc_add(h, h, HOST_MIR(pix.by[r]));
		else if (pix.step[r]==STEP_MEMORY) ppc_add(h, h, by_memory[r]);
	}
	pixel_index();
	if (row) IMM_OP(14, HOST_R7, HOST_R7, 1);
	else ppc_rlwinm(HOST_R7, HOST_R7, 0, 0, 31);
	if (pix.see_through) {
		IMM_OP(11, 0, HOST_R3, 0);
		IMM_OP(16, 4, 2, 16);                                           // bne to the store
		IMM_OP(14, cycles, cycles, 1);                                  // the store takes no cycle
		IMM_OP(16, 16, 0, (Bits)(top-cache.pos)&0xFFFC);                // bdnz
		IMM_OP(16, 20, 0, 12);                                          // out of the loop
	}
	IMM_OP(38, HOST_R3, HOST_R7, 0);                                    // stb
	IMM_OP(16, 16, 0, (Bits)(top-cache.pos)&0xFFFC);
	if (stop) pixel_here(stop);
	if (!row) {
		EXT_OP(HOST_R5, 9, 0, 339, 0);                                  // mfctr: rounds that are left
		ppc_sub(HOST_R8, HOST_R8, HOST_R5);
	} else ppc_add(to, to, HOST_R8);
	ppc_sub(ecx, ecx, HOST_R8);
	IMM_OP(7, HOST_R5, HOST_R8, pix.count);                             // mulli
	ppc_sub(cycles, cycles, HOST_R5);
	for (Bitu i=0;i<outs;i++) pixel_here(out[i]);
	dyn_keep_to = cache.pos;
	for (int r=0;r<8;r++) if (pix.step[r]) mir_written(r);
	mir_written(MIR_CYCLES);
}
