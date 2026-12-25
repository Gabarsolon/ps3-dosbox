/*
	PowerPC backend: puts the instructions of a finished block into a better order.

	The PPE runs instructions strictly in order, up to two per cycle. Every simple
	result is ready after 2 cycles and a loaded value after 5, so code that does one
	thing after the other mostly waits. This file takes each stretch of straight
	code, finds out which instruction needs which value, and

	- folds addresses that are known: such reads need no check, and such writes to
	  one page share the lookup in the TLB,
	- uses a value that was just stored to a known address instead of loading it
	  again (a load right after the store costs about 50 cycles),
	- drops results that nobody uses,
	- gives temporary values other registers, so that they do not wait for each
	  other,
	- loads before the check of the address is finished: the address is cut to the
	  size of the guest memory first, so the load can always be done,
	- orders everything by the longest way to the end.

	Only for flat programs: no memory access can raise an exception there, so the
	guest registers need not be exact at each of them (with paging, the handler of a
	page fault runs inside the access, see dynrec_paged_read()). The exception
	is a write into the block itself. If the address is known, that stretch keeps
	its order; a write through a register into the rest of its own block is not
	handled. The code for
	rare cases at the end of the block saves the temporary registers it changes.
*/

enum { SCH_INPUT = 2560, SCH_NODES = 640, SCH_VALUES = 900, SCH_EDGES = 12000, SCH_REGION = 170 };
enum { SCH_FX, SCH_LS, SCH_BR, SCH_FP };
enum { SCH_CR = 32, SCH_CA = 40, SCH_REGS = 41 };	// numbers behind the general registers
enum { SCH_NOMEM, SCH_HOST_LOAD, SCH_HOST_STORE, SCH_LOAD, SCH_STORE };
enum { SCH_PLAIN, SCH_CHECK, SCH_CHECKED_STORE, SCH_CHECKED_LOAD };
#define SCH_CONST (-2)	// the base of a value that is a constant
// The registers of the FPU and cr2 (number 32) keep their names, ppc64be_x87.h
// already takes a new one for each result.
enum { SCH_FPRS = 33, SCH_FP_CR2 = 32 };
// where host memory is
enum {
	SCH_ANYWHERE = -1,
	SCH_HOST = -3,		// a known address
	SCH_STACK = -4,		// offset from r1
	SCH_TABLE = -5,		// something the generated code never changes
	SCH_CODE = -6		// guest memory, somewhere
};
// a load needs this long after the store to the same place
#define SCH_FORWARD 45
#define SCH_ALL (~0ull)

// what an instruction reads and writes
struct SchInfo {
	int def,def_shift,uses,use[3],use_shift[3];
	int cr_def;
	bool tied,carry;
	Bitu unit,latency,mem;
	int fp_def,fp_uses,fp_use[3];
};

struct SchNode {
	Bit32u op;
	Bit8u unit,latency,mem,size,kind;
	bool dead,tied,carry;
	Bit8s uses;
	Bit8u use_shift[4],def_shift;	// 255: not a part of the instruction
	Bit16s use[4],def,cr_def,cr_use[2];
	Bit16s root;			// address of guest memory
	Bit32u offset;
	Bit16s record;
	bool below;				// the check of the page border: too low, not too high
	Bit8s fp_def,fp_uses,fp_use[3];
	Bit16s waits,first_edge;	// for the order
	Bit32s ready,priority;
};

struct SchValue {
	Bit16s fixed;			// register it has to be in, or -1
	Bit16s def,check;		// nodes: made by, final after
	Bit16s root,copy;		// value = root + offset; the same as copy
	Bit32u offset;
	Bit64s number;			// if root is SCH_CONST
	Bit16s uses,left;
	Bit8s reg;
};

static struct {
	Bit32u in[SCH_INPUT],out[SCH_INPUT+SCH_INPUT/4];
	Bit16s map[SCH_INPUT+1];
	Bit16s record[SCH_INPUT];	// slow path that starts here
	bool guard[SCH_INPUT];		// a branch to a rare case that needs no temporary register
	bool keep[SCH_INPUT];		// stays as it is
	bool label[SCH_INPUT+1],inside[SCH_INPUT+1];
	Bit64u live[SCH_INPUT+1];
	Bit64u made[SCH_INPUT+1];	// registers that code before this place has set
	Bit64u through;			// needed behind the stretch, set before it
	Bitu count,used;
	SchNode node[SCH_NODES];
	SchValue value[SCH_VALUES];
	struct { Bit16s to,next; Bit8u latency; } edge[SCH_EDGES];
	int nodes,values,edges;
	Bit16s cur[SCH_REGS];		// the value that is in a register now
	Bit16s order[SCH_NODES];
	struct { Bit32u address; Bit16s value,cr; } page[8];
	struct { Bit32u address; Bit16s value,shadow; } stored[16];
	struct { Bit32u table,offset; Bit16s root,host,cr,place; } look[8];	// pages that were looked up
	int pages,stores,looks;
	SlowPath saved[129];
	int window;					// how far a value may be kept for another use
	bool failed;
	bool rare;	// there was an access with a rare case
} sch;

static Bitu sch_regions,sch_failed;

static INLINE bool sch_temporary(int r) {
	return r==0 || (r>=3 && r<=12) || r==HOST_R29 || r>=SCH_CR;
}

static bool sch_info(Bit32u op,SchInfo& f) {
	const int d = (op>>21)&31, a = (op>>16)&31, b = (op>>11)&31;
	f.def = f.cr_def = -1;
	f.uses = 0;
	f.tied = f.carry = false;
	f.unit = SCH_FX;
	f.latency = 2;
	f.mem = SCH_NOMEM;
	f.fp_def = -1;
	f.fp_uses = 0;
	const auto use = [&f](int r,int shift) { f.use[f.uses] = r; f.use_shift[f.uses++] = shift; };
	const auto def = [&f](int r,int shift) { f.def = r; f.def_shift = shift; };
	const auto load = [&f]() { f.unit = SCH_LS; f.latency = 5; f.mem = SCH_HOST_LOAD; };
	const auto store = [&f]() { f.unit = SCH_LS; f.latency = 1; f.mem = SCH_HOST_STORE; };
	switch (op>>26) {
	case 7: def(d,21); use(a,16); f.latency = 6; return true;           // mulli
	case 8: case 12: def(d,21); use(a,16); f.carry = true; return true; // subfic, addic
	case 10: case 11: f.cr_def = d>>2; use(a,16); return true;          // cmpli, cmpi
	case 14: case 15: def(d,21); if (a) use(a,16); return true;         // addi, addis
	case 24: case 25: case 26: case 27: def(a,16); use(d,21); return true;
	case 28: case 29: def(a,16); use(d,21); f.cr_def = 0; return true;  // andi., andis.
	case 20: def(a,16); use(d,21); use(a,16); f.tied = true; return !(op&1);
	case 21: def(a,16); use(d,21); if (op&1) f.cr_def = 0; return true;
	case 23: def(a,16); use(d,21); use(b,11); return !(op&1);
	case 30: def(a,16); use(d,21); return !(op&1) && ((op>>2)&7)<3;
	case 32: case 34: case 40: case 42: def(d,21); if (a) use(a,16); load(); return true;
	case 58: def(d,21); if (a) use(a,16); load(); return (op&3)!=1;
	case 36: case 38: case 44: use(d,21); if (a) use(a,16); store(); return true;
	case 62: use(d,21); if (a) use(a,16); store(); return !(op&3);
	case 48: case 50: f.fp_def = d; if (a) use(a,16); load(); f.latency = 7; return true;  // lfs, lfd
	case 52: case 54: f.fp_use[f.fp_uses++] = d; if (a) use(a,16); store(); return true;     // stfs, stfd
	case 63: {
		f.unit = SCH_FP;
		f.latency = 10;
		f.fp_def = d;
		const auto fp_use = [&f](int r) { f.fp_use[f.fp_uses++] = r; };
		if (op&1) return false;
		switch ((op>>1)&31) {
		case 18: fp_use(a); fp_use(b); f.latency = 40; return true;      // fdiv
		case 20: case 21: fp_use(a); fp_use(b); return true;            // fsub, fadd
		case 25: fp_use(a); fp_use((op>>6)&31); return true;            // fmul
		case 23: fp_use(a); fp_use(b); fp_use((op>>6)&31); return true; // fsel
		}
		switch ((op>>1)&1023) {
		case 40: case 264: case 12: case 14: case 15: case 814: case 815: case 846: fp_use(b); return true;
		case 0:                                                         // fcmpu
			fp_use(a);
			fp_use(b);
			f.fp_def = SCH_FP_CR2;
			return d==2<<2;
		}
		return false;
	}
	case 31: break;
	default: return false;
	}
	if (op&1) return false;
	switch ((op>>1)&1023) {
	case 235: case 75: case 11: case 233: f.latency = 9;                // products
	// fall through
	case 266: case 40: def(d,21); use(a,16); use(b,11); return true;    // add, subf
	case 104: def(d,21); use(a,16); return true;                        // neg
	case 792: f.carry = true;                                           // sraw
	// fall through
	case 28: case 60: case 444: case 412: case 316: case 476: case 124: case 284:
	case 24: case 536: case 27: case 539: def(a,16); use(d,21); use(b,11); return true;
	case 19:                                                            // mfocrf
		def(d,21);
		f.fp_use[f.fp_uses++] = SCH_FP_CR2;
		f.latency = 12;
		return (op&0x001FF000)==(1u<<20 | 0x20u<<12);
	case 824: case 826: case 827: f.carry = true;                       // srawi, sradi
	// fall through
	case 26: case 58: case 954: case 922: case 986: def(a,16); use(d,21); return true;
	case 0: case 32: f.cr_def = d>>2; use(a,16); use(b,11); return true;
	case 534: case 790: case 87: case 23: case 279:
		def(d,21); if (a) use(a,16); use(b,11); load(); return true;
	case 662: case 918: case 215: case 151:
		use(d,21); if (a) use(a,16); use(b,11); store(); return true;
	default: return false;
	}
}

static int sch_new_value(int fixed,int def) {
	if (sch.values>=SCH_VALUES) { sch.failed = true; return 0; }
	SchValue& v = sch.value[sch.values];
	v.fixed = (Bit16s)fixed;
	v.def = (Bit16s)def;
	v.check = v.copy = -1;
	v.root = (Bit16s)sch.values;
	v.offset = 0;
	v.number = 0;
	v.uses = 0;
	v.reg = -1;
	return sch.values++;
}

// the value in a register
static int sch_current(int r) {
	if (sch.cur[r]<0) sch.cur[r] = (Bit16s)sch_new_value(r, -1);	// from before
	return sch.cur[r];
}

// can this value still be read? A temporary register from before the stretch is not
// saved in the rare cases, so it is lost behind the first access that has one, even if
// a copy of it in another register says that it is known. (Doom: r3 after a write to
// the video memory)
static INLINE bool sch_available(int v) {
	const int r = sch.value[v].fixed;
	if (r>=0 && sch.rare && r!=HOST_R29 && sch_temporary(r)) return false;
	return r<0 || sch.cur[r]==v;
}

// is it near enough to be worth a register all the time?
static INLINE bool sch_near(int v) {
	return sch.value[v].fixed>=0 || (sch.value[v].def>=0 && sch.nodes-sch.value[v].def<=sch.window);
}

// the value a copy was made of, if it is still there
static int sch_resolve(int v) {
	while (sch.value[v].copy>=0) {
		const int w = sch.value[v].copy;
		if (!sch_available(w) || sch.value[w].fixed==0) break;
		v = w;
	}
	return v;
}

static SchNode& sch_add(Bit32u op,Bitu unit,Bitu latency) {
	if (sch.nodes>=SCH_NODES) { sch.failed = true; sch.nodes--; }
	SchNode& n = sch.node[sch.nodes++];
	n.op = op;
	n.unit = (Bit8u)unit;
	n.latency = (Bit8u)latency;
	n.mem = SCH_NOMEM;
	n.size = 0;
	n.kind = SCH_PLAIN;
	n.dead = n.tied = n.carry = false;
	n.uses = 0;
	n.def = n.cr_def = n.cr_use[0] = n.cr_use[1] = n.root = n.record = -1;
	n.offset = 0;
	n.below = false;
	n.fp_def = -1;
	n.fp_uses = 0;
	return n;
}

static void sch_use(SchNode& n,int v,Bitu shift) {
	n.use[n.uses] = (Bit16s)v;
	n.use_shift[n.uses++] = (Bit8u)shift;
}

// the value that the node makes; reg: register of the original code or -1
static int sch_def(SchNode& n,Bitu shift,int reg=-1) {
	const int v = sch_new_value(reg>=0 && !sch_temporary(reg) ? reg : -1, (int)(&n-sch.node));
	n.def = (Bit16s)v;
	n.def_shift = (Bit8u)shift;
	if (reg>=0) sch.cur[reg] = (Bit16s)v;
	return v;
}
static int sch_cr_def(SchNode& n) {
	return n.cr_def = (Bit16s)sch_new_value(-1, (int)(&n-sch.node));
}

static void sch_number(int v,Bit64s number) {
	sch.value[v].root = SCH_CONST;
	sch.value[v].number = number;
	sch.value[v].offset = (Bit32u)number;
}

// d = a + imm (addi or addis)
static int sch_add_imm(int a,Bit32u imm) {
	const bool high = (Bit32u)(Bit32s)(Bit16s)imm!=imm;
	SchNode& n = sch_add(PPC_IMM(high ? 15 : 14, 0, 0, high ? imm>>16 : imm), SCH_FX, 2);
	if (a>=0) sch_use(n, a, 16);
	const int v = sch_def(n, 21);
	const Bit64s add = high ? (Bit64s)(Bit32s)(imm&0xFFFF0000) : (Bit64s)(Bit16s)imm;
	if (a<0) sch_number(v, add);
	else if (sch.value[a].root==SCH_CONST) sch_number(v, sch.value[a].number+add);
	else {
		sch.value[v].root = sch.value[a].root;
		sch.value[v].offset = sch.value[a].offset+(Bit32u)add;
	}
	return v;
}

// A value root + offset (the lower 32 bits count), or a constant; from: a value
// with this root that can be read now. clean: the upper half has to be 0.
static int sch_sum(int root,Bit32u offset,int from,bool clean=false) {
	int best = -1;
	for (int v=sch.values-1;v>=0;v--) {
		const SchValue& s = sch.value[v];
		if (s.root!=root || !sch_available(v) || s.fixed==0 || !sch_near(v)) continue;
		if (clean && s.number!=(Bit64s)(Bit32u)s.number) continue;
		const Bit32u delta = offset-s.offset;
		if (!delta) return v;
		if (best<0 && ((Bit32u)(Bit32s)(Bit16s)delta==delta || !(delta&0xFFFF))) best = v;
	}
	if (root==SCH_CONST && (Bit32u)(Bit32s)(Bit16s)offset==offset) return sch_add_imm(-1, offset);
	if (best>=0) return sch_add_imm(best, offset-sch.value[best].offset);
	const Bit32u delta = root==SCH_CONST ? offset : offset-sch.value[from].offset;
	const Bit32u low = (Bit32u)(Bit32s)(Bit16s)delta;
	if (delta==low || !(delta&0xFFFF)) return sch_add_imm(root==SCH_CONST ? -1 : from, delta);
	return sch_add_imm(sch_add_imm(root==SCH_CONST ? -1 : from, delta-low), low);
}

static INLINE bool sch_low_memory(void) {
	return (Bitu)mem_linear_base<0x70000000;
}

// a constant address of plain memory above 1 MB
static bool sch_plain_memory(int v,Bitu size) {
	const SchValue& a = sch.value[v];
	return a.root==SCH_CONST && a.offset>=0x100000 && a.offset-0x100000<mem_linear_limit &&
		(a.offset&4095)<=4096-size && sch_low_memory();
}

static INLINE bool sch_overlap(const SchNode& a,const SchNode& b) {
	if (a.root!=b.root) return true;
	const Bit32u d = a.offset-b.offset;
	return d<b.size || 0u-d<a.size;
}

// Has this stretch stored to a constant address? Then take the value from there.
static bool sch_known(Bit32u address,HostReg reg) {
	for (int i=0;i<sch.stores;i++) if (sch.stored[i].address==address) {
		int v = sch.stored[i].value;
		if (!sch_available(v) || sch.value[v].fixed==0) v = sch.stored[i].shadow;
		if (!sch_near(v)) return false;
		SchNode& n = sch_add(PPC_EXT(0, 0, 0, 444, 0), SCH_FX, 2);
		sch_use(n, v, 21);
		sch_use(n, v, 11);
		const int d = sch_def(n, 16, reg);
		sch.value[d].copy = (Bit16s)v;
		return true;
	}
	return false;
}

// a copy of a value that will be stored, in case its register changes; mostly not needed
static int sch_shadow(int val) {
	if (sch.value[val].fixed<0) return val;
	SchNode& n = sch_add(PPC_EXT(0, 0, 0, 444, 0), SCH_FX, 2);
	sch_use(n, val, 21);
	sch_use(n, val, 11);
	const int shadow = sch_def(n, 16);
	sch.value[shadow].copy = (Bit16s)val;
	return shadow;
}

// Which stored values are still known behind this store? shadow: -1 if its own value is not.
static void sch_stored(const SchNode& store,int val,int shadow) {
	int kept = 0;
	for (int i=0;i<sch.stores;i++) {
		SchNode old;
		old.root = SCH_CONST;
		old.offset = sch.stored[i].address;
		old.size = 4;
		if (!sch_overlap(store, old)) sch.stored[kept++] = sch.stored[i];
	}
	sch.stores = kept;
	if (shadow<0) return;
	if (kept==16) {
		for (int i=1;i<16;i++) sch.stored[i-1] = sch.stored[i];
		kept--;
	}
	sch.stored[kept].address = store.offset;
	sch.stored[kept].value = (Bit16s)val;
	sch.stored[kept].shadow = (Bit16s)shadow;
	sch.stores = kept+1;
}

// A block that changes its own code stops at this write (SMC_CURRENT_BLOCK) and
// needs exact registers there: leave the stretch as it was. The code that was only
// looked at (dyn_scanned) belongs to the block as well. (Duke Nukem 3D)
static bool sch_own_code(int root,Bit32u offset,Bitu size) {
	const Bit32u end = decode.code>dyn_scanned ? decode.code : dyn_scanned;
	return root==SCH_CONST && offset+size>(Bit32u)decode.code_start && offset<end;
}

// a read with dyn_linear_read()
static void sch_read(int k) {
	auto& slow = slow_paths[k];
	const int a = sch_resolve(sch_current(slow.addr));
	const Bitu size = slow.size;
	const Bitu code = size==4 ? 534 : size==2 ? 790 : 87;
	if (sch_plain_memory(a, size)) {
		slow.kind = SLOW_NONE;
		const Bit32u address = sch.value[a].offset;
		if (size==4 && sch_known(address, slow.val)) return;
		const Bit32u host = (Bit32u)(Bitu)mem_linear_base-0x100000+address;
		SchNode* n;
		if (size==1) {
			const Bit32u low = (Bit32u)(Bit32s)(Bit16s)host;
			const int base = sch_sum(SCH_CONST, host-low, -1, true);
			n = &sch_add(PPC_IMM(34, 0, 0, low), SCH_LS, 5);            // lbz
			sch_use(*n, base, 16);
		} else {
			const int base = sch_sum(SCH_CONST, host, -1, true);
			n = &sch_add(PPC_EXT(0, 0, 0, code, 0), SCH_LS, 5);
			sch_use(*n, base, 11);
		}
		n->mem = SCH_LOAD;
		n->size = (Bit8u)size;
		n->root = SCH_CONST;
		n->offset = address;
		sch_def(*n, 21, slow.val);
		return;
	}
	const Bit16s root = sch.value[a].root;
	const Bit32u offset = sch.value[a].offset;
	const int v = sch_sum(root, offset-0x100000, a);
	SchNode& compare = sch_add(PPC_EXT(0, 0, 0, 32, 0), SCH_FX, 2);     // cmplw
	sch_use(compare, v, 16);
	sch_use(compare, sch_current(HOST_MIR(MIR_LIMIT)), 11);
	const int cr = sch_cr_def(compare);
	SchNode& cut = sch_add(PPC_RLW(21, 0, 0, 0, __builtin_clz(mem_linear_mask), 31, 0), SCH_FX, 2);
	sch_use(cut, v, 21);
	const int index = sch_def(cut, 16);
	SchNode& load = sch_add(PPC_EXT(0, HOST_R27, 0, code, 0), SCH_LS, 5);
	sch_use(load, index, 11);
	load.mem = SCH_LOAD;
	load.size = (Bit8u)size;
	load.root = root;
	load.offset = offset;
	const int d = sch_def(load, 21, slow.val);
	SchNode& check = sch_add(PPC_IMM(16, 6, 0, 0), SCH_BR, 1);          // bge-
	check.kind = SCH_CHECK;
	check.mem = SCH_LOAD;
	check.size = (Bit8u)size;
	check.root = root;
	check.offset = offset;
	check.record = (Bit16s)k;
	check.cr_use[0] = (Bit16s)cr;
	sch_use(check, v, 255);
	sch_use(check, d, 255);
	sch.value[d].check = (Bit16s)(&check-sch.node);
	sch.rare = true;
}

// a write with gen_host_address(), gen_guest_store()
static void sch_write(int k) {
	auto& slow = slow_paths[k];
	const int a = sch_resolve(sch_current(slow.addr)), val = sch_resolve(sch_current(slow.val));
	const Bitu size = slow.size;
	const Bit16s root = sch.value[a].root;
	const Bit32u offset = sch.value[a].offset;
	const Bitu wide = sizeof(HostPt)==8;
	if (sch.value[val].fixed==0) sch.failed = true;	// the rare case needs r0
	if (sch_own_code(root, offset, size)) sch.failed = true;
	const Bit32u table = ppc_addr32(&paging.tlb.write[0]);
	const bool plain = sch_plain_memory(a, size);
	int cr = -1, cross = -1, host;
	if (plain) {
		const Bit32u entry = table+(offset>>12)*(Bit32u)sizeof(HostPt);
		for (int i=0;i<sch.pages;i++) if (sch.page[i].address==entry && sch_near(sch.page[i].cr)) cr = sch.page[i].cr;
		if (cr<0) {
			const Bit32u low = (Bit32u)(Bit32s)(Bit16s)entry;
			const int base = sch_sum(SCH_CONST, entry-low, -1, true);
			SchNode& look = sch_add(PPC_IMM(wide ? 58 : 32, 0, 0, low), SCH_LS, 5);
			sch_use(look, base, 16);
			look.mem = SCH_HOST_LOAD;
			look.root = SCH_TABLE;
			const int t = sch_def(look, 21);
			SchNode& test = sch_add(PPC_IMM(11, wide, 0, 0), SCH_FX, 2); // cmpdi/cmpwi
			sch_use(test, t, 16);
			cr = sch_cr_def(test);
			auto& p = sch.page[sch.pages<8 ? sch.pages++ : 7];
			p.address = entry;
			p.cr = (Bit16s)cr;
		}
		const Bit32u address = (Bit32u)(Bitu)mem_linear_base-0x100000+offset;
		host = sch_sum(SCH_CONST, address, -1, true);
	} else {
		const Bitu shift = wide ? 3 : 2;
		if (size>1) {
			SchNode& in_page = sch_add(PPC_RLW(21, 0, 0, 0, 20, 31, 0), SCH_FX, 2);
			sch_use(in_page, a, 21);
			const int p = sch_def(in_page, 16);
			SchNode& test = sch_add(PPC_IMM(10, 0, 0, 4096-size), SCH_FX, 2);
			sch_use(test, p, 16);
			cross = sch_cr_def(test);
		}
		SchNode& index = sch_add(PPC_RLW(21, 0, 0, 20+shift, 12-shift, 31-shift, 0), SCH_FX, 2);
		sch_use(index, a, 21);
		const int i = sch_def(index, 16);
		SchNode& high = sch_add(PPC_IMM(15, 0, 0, (table+0x8000u)>>16), SCH_FX, 2);
		sch_use(high, i, 16);
		const int h = sch_def(high, 21);
		SchNode& look = sch_add(PPC_IMM(wide ? 58 : 32, 0, 0, table), SCH_LS, 5);
		sch_use(look, h, 16);
		look.mem = SCH_HOST_LOAD;
		look.root = SCH_TABLE;
		const int t = sch_def(look, 21);
		SchNode& test = sch_add(PPC_IMM(11, wide, 0, 0), SCH_FX, 2);
		sch_use(test, t, 16);
		cr = sch_cr_def(test);
		int from = a;
		if (wide) {
			SchNode& clean = sch_add(PPC_RLW(21, 0, 0, 0, 0, 31, 0), SCH_FX, 2);
			sch_use(clean, a, 21);
			from = sch_def(clean, 16);
		}
		SchNode& sum = sch_add(PPC_EXT(0, 0, 0, 266, 0), SCH_FX, 2);
		sch_use(sum, t, 16);
		sch_use(sum, from, 11);
		host = sch_def(sum, 21);
		if (!wide) {
			SchNode& clean = sch_add(PPC_RLW(21, 0, 0, 0, 0, 31, 0), SCH_FX, 2);
			sch_use(clean, host, 21);
			host = sch_def(clean, 16);
		}
	}
	const int shadow = plain && size==4 ? sch_shadow(val) : -1;
	SchNode& store = sch_add(size==1 ? PPC_IMM(38, 0, 0, 0) : PPC_EXT(0, 0, 0, size==4 ? 662 : 918, 0), SCH_LS, 1);
	store.kind = SCH_CHECKED_STORE;
	store.mem = SCH_STORE;
	store.size = (Bit8u)size;
	store.root = root;
	store.offset = offset;
	store.record = (Bit16s)k;
	store.cr_use[0] = (Bit16s)cr;
	store.cr_use[1] = (Bit16s)cross;
	sch_use(store, val, 21);
	sch_use(store, host, size==1 ? 16 : 11);
	slow.is_number = plain;
	slow.number = offset;
	if (!plain) sch_use(store, a, 255);
	sch.rare = true;

	sch_stored(store, val, shadow);
}

/*
	A read or write with gen_host_address() in a program with paging. Accesses to
	the same page share the lookup: each checks that it stays inside the page, and that
	the page was there. All reads come behind their checks (host address 0 cannot be
	read), but that costs nothing if the branch is predicted.
*/
static void sch_paged(int k,bool write) {
	auto& slow = slow_paths[k];
	const int a = sch_resolve(sch_current(slow.addr));
	const int val = write ? sch_resolve(sch_current(slow.val)) : -1;
	const Bitu size = slow.size;
	const Bit16s root = sch.value[a].root;
	const Bit32u offset = sch.value[a].offset;
	const Bitu wide = sizeof(HostPt)==8, shift = wide ? 3 : 2;
	const bool number = root==SCH_CONST && (offset&4095)+size<=4096;
	if (write && (sch.value[val].fixed==0 || sch_own_code(root, offset, size))) {
		sch.failed = true;
		return;
	}
	// normal memory? (video memory can give back something else)
	const bool plain = number && size==4 && get_tlb_read(offset) && get_tlb_write(offset);
	if (!write && plain && sch_known(offset, slow.val)) {
		slow.kind = SLOW_NONE;
		return;
	}
	const Bit32u table = write ? ppc_addr32(&paging.tlb.write[0]) : ppc_addr32(&paging.tlb.read[0]);
	int found = -1;
	for (int i=sch.looks-1;i>=0 && found<0;i--) {
		const auto& l = sch.look[i];
		if (l.table!=table || l.root!=root || !sch_near(l.host) || !sch_near(l.cr)) continue;
		const Bit32s d = (Bit32s)(offset-l.offset);
		if (number ? (offset^l.offset)>>12 : (d<=-2048 || d>=2048 || (d<0 && (Bitu)-d<size) || !sch_near(l.place))) continue;
		found = i;
	}
	if (found<0) {
		int t,x,place = -1;
		if (number) {
			const Bit32u entry = table+(offset>>12)*(Bit32u)sizeof(HostPt);
			const Bit32u low = (Bit32u)(Bit32s)(Bit16s)entry;
			const int base = sch_sum(SCH_CONST, entry-low, -1, true);
			SchNode& look = sch_add(PPC_IMM(wide ? 58 : 32, 0, 0, low), SCH_LS, 5);
			sch_use(look, base, 16);
			look.mem = SCH_HOST_LOAD;
			look.root = SCH_TABLE;
			t = sch_def(look, 21);
			x = sch_sum(SCH_CONST, offset, -1, true);
		} else {
			SchNode& in_page = sch_add(PPC_RLW(21, 0, 0, 0, 20, 31, 0), SCH_FX, 2);
			sch_use(in_page, a, 21);
			place = sch_def(in_page, 16);
			SchNode& index = sch_add(PPC_RLW(21, 0, 0, 20+shift, 12-shift, 31-shift, 0), SCH_FX, 2);
			sch_use(index, a, 21);
			const int i = sch_def(index, 16);
			SchNode& high = sch_add(PPC_IMM(15, 0, 0, (table+0x8000u)>>16), SCH_FX, 2);
			sch_use(high, i, 16);
			const int h = sch_def(high, 21);
			SchNode& look = sch_add(PPC_IMM(wide ? 58 : 32, 0, 0, table), SCH_LS, 5);
			sch_use(look, h, 16);
			look.mem = SCH_HOST_LOAD;
			look.root = SCH_TABLE;
			t = sch_def(look, 21);
			x = a;
			if (wide) {
				SchNode& clean = sch_add(PPC_RLW(21, 0, 0, 0, 0, 31, 0), SCH_FX, 2);
				sch_use(clean, a, 21);
				x = sch_def(clean, 16);
			}
		}
		SchNode& test = sch_add(PPC_IMM(11, wide, 0, 0), SCH_FX, 2);        // cmpdi/cmpwi
		sch_use(test, t, 16);
		const int cr = sch_cr_def(test);
		SchNode& sum = sch_add(PPC_EXT(0, 0, 0, 266, 0), SCH_FX, 2);
		sch_use(sum, t, 16);
		sch_use(sum, x, 11);
		int host = sch_def(sum, 21);
		if (!wide) {
			SchNode& clean = sch_add(PPC_RLW(21, 0, 0, 0, 0, 31, 0), SCH_FX, 2);
			sch_use(clean, host, 21);
			host = sch_def(clean, 16);
		}
		if (sch.looks==8) {
			for (int i=1;i<8;i++) sch.look[i-1] = sch.look[i];
			sch.looks--;
		}
		found = sch.looks++;
		auto& l = sch.look[found];
		l.table = table;
		l.root = root;
		l.offset = offset;
		l.host = (Bit16s)host;
		l.cr = (Bit16s)cr;
		l.place = (Bit16s)place;
	}
	const auto l = sch.look[found];
	const Bit32s d = (Bit32s)(offset-l.offset);
	int cross = -1;
	if (!number && (d || size>1)) {
		SchNode& test = sch_add(PPC_IMM(10, 0, 0, d<0 ? (Bit32u)-d : 4096-(Bit32u)size-(Bit32u)d), SCH_FX, 2); // cmplwi
		sch_use(test, l.place, 16);
		cross = sch_cr_def(test);
	}
	int host = l.host, more = -1;
	if (d>0 && d<2048) more = sch_sum(SCH_CONST, (Bit32u)d, -1, true);
	else if (d) host = sch_add_imm(host, (Bit32u)d);
	const int shadow = write && plain ? sch_shadow(val) : -1;
	const Bitu code = write ? (size==4 ? 662 : size==2 ? 918 : 215) : (size==4 ? 534 : size==2 ? 790 : 87);
	SchNode& n = sch_add(PPC_EXT(0, 0, 0, code, 0), SCH_LS, write ? 1 : 5);
	n.kind = write ? SCH_CHECKED_STORE : SCH_CHECKED_LOAD;
	n.mem = write ? SCH_STORE : SCH_LOAD;
	n.size = (Bit8u)size;
	n.root = root;
	n.offset = offset;
	n.record = (Bit16s)k;
	n.below = d<0;
	n.cr_use[0] = l.cr;
	n.cr_use[1] = (Bit16s)cross;
	if (write) sch_use(n, val, 21);
	if (more>=0) sch_use(n, more, 16);
	sch_use(n, host, 11);
	slow.is_number = number;
	slow.number = offset;
	if (!number) sch_use(n, a, 255);
	if (write) sch_stored(n, val, shadow);
	else sch_def(n, 21, slow.val);
	sch.rare = true;
}

// Numbers inside code that changes itself are read from the guest memory with their
// host address (decode_fetchd_imm). Such a load has to stay behind the write that
// changes the number, so it counts as a guest access.
static void sch_code_number(SchNode& n,const int* use,int uses) {
	Bit32u address = 0;
	for (int i=0;i<uses;i++) {
		const SchValue& v = sch.value[use[i]];
		if (v.root!=SCH_CONST) return;
		address += (Bit32u)v.number;
	}
	const Bitu kind = n.op>>26, x = (n.op>>1)&1023;
	if (kind!=31) address += (Bit32u)(Bit32s)(Bit16s)(kind==58 ? n.op&0xFFFC : n.op&0xFFFF);
	const Bit32u guest = address-((Bit32u)(Bitu)mem_linear_base-0x100000);
	if (guest>=(Bit32u)MEM_TotalPages()*4096) return;
	n.mem = SCH_LOAD;
	n.root = dyn_linear ? SCH_CONST : SCH_CODE;	// with paging its address is not known
	n.offset = guest;
	n.size = kind==58 ? 8 : kind==32 || (kind==31 && (x==534 || x==23)) ? 4 : kind==34 || (kind==31 && x==87) ? 1 : 2;
}

// Where in host memory? The size is only needed for the stack and cpu_regs.
static void sch_host_place(SchNode& n,const int* use,int uses) {
	const Bitu kind = n.op>>26;
	if (kind==31 || !uses || !(n.op>>16 & 31)) return;
	const SchValue& base = sch.value[use[uses-1]];	// the base is the last one
	const Bit32u imm = (Bit32u)(Bit32s)(Bit16s)(kind==58 || kind==62 ? n.op&0xFFFC : n.op&0xFFFF);
	if (base.root==SCH_CONST) {
		n.root = SCH_HOST;
		n.offset = (Bit32u)base.number+imm;
	} else if (base.fixed==HOST_R1) {
		n.root = SCH_STACK;
		n.offset = imm;
	} else if (base.fixed==FC_REGS_ADDR) {
		n.root = SCH_HOST;
		n.offset = ppc_addr32(&cpu_regs)+imm;
	} else return;
	switch (kind) {
	case 50: case 54: case 58: case 62: n.size = 8; break;
	case 34: case 38: n.size = 1; break;
	case 40: case 42: case 44: n.size = 2; break;
	default: n.size = 4; break;
	}
}

// any other instruction
static bool sch_plain(Bit32u op) {
	if (op==PPC_NOP) return true;
	SchInfo f;
	if (!sch_info(op, f)) return false;
	int use[3];
	for (int i=0;i<f.uses;i++) use[i] = f.tied && i==1 ? sch_current(f.use[i]) : sch_resolve(sch_current(f.use[i]));
	SchNode& n = sch_add(op, f.unit, f.latency);
	n.mem = (Bit8u)f.mem;
	n.tied = f.tied;
	n.carry = f.carry;
	if (f.mem==SCH_HOST_LOAD) sch_code_number(n, use, f.uses);
	if (n.mem==SCH_HOST_LOAD || n.mem==SCH_HOST_STORE) sch_host_place(n, use, f.uses);
	n.fp_def = (Bit8s)f.fp_def;
	n.fp_uses = (Bit8s)f.fp_uses;
	for (int i=0;i<f.fp_uses;i++) n.fp_use[i] = (Bit8s)f.fp_use[i];
	for (int i=0;i<f.uses;i++) sch_use(n, use[i], f.use_shift[i]);
	if (f.cr_def>=0) sch.cur[SCH_CR+f.cr_def] = (Bit16s)sch_cr_def(n);
	if (f.def<0) return true;
	const int d = sch_def(n, f.def_shift, f.def);
	SchValue& v = sch.value[d];
	const SchValue* s = f.uses ? &sch.value[use[0]] : 0;
	const bool number = s && s->root==SCH_CONST;
	const Bit32u imm = op&0xFFFF;
	switch (op>>26) {
	case 14: case 15: {
		const Bit64s add = op>>26==15 ? (Bit64s)(Bit32s)(imm<<16) : (Bit64s)(Bit16s)imm;
		if (!s) sch_number(d, add);
		else if (number) sch_number(d, s->number+add);
		else {
			v.root = s->root;
			v.offset = s->offset+(Bit32u)add;
		}
		break;
	}
	case 24: if (number) sch_number(d, s->number|(Bit64s)imm); break;
	case 25: if (number) sch_number(d, s->number|((Bit64s)imm<<16)); break;
	case 21: {
		const Bitu sh = (op>>11)&31, mb = (op>>6)&31, me = (op>>1)&31;
		if (mb>me) break;
		if (number) {
			Bit32u x = (Bit32u)s->number;
			if (sh) x = x<<sh | x>>(32-sh);
			sch_number(d, (Bit64s)(x & (0xFFFFFFFFu>>mb) & (0xFFFFFFFFu<<(31-me))));
		} else if (!sh && !mb && me==31) {
			v.root = s->root;
			v.offset = s->offset;
		}
		break;
	}
	case 31:
		if (((op>>1)&1023)==444 && use[0]==use[1]) {	// a copy
			v.copy = (Bit16s)use[0];
			v.root = s->root;
			v.offset = s->offset;
			v.number = s->number;
		}
		break;
	}
	return true;
}

// values that code behind the stretch needs in their registers
static bool sch_finish(Bit64u live) {
	int last = -1;
	for (int i=0;i<sch.nodes;i++) if (sch.node[i].kind!=SCH_PLAIN) last = i;
	for (int r=0;r<SCH_CA;r++) {
		const int w = sch.cur[r];
		if (w<0 || !sch_temporary(r) || !(live>>r & 1) || sch.value[w].fixed==r) continue;
		const bool behind = sch.value[w].def>=last || sch.value[w].check==last;
		if (sch.value[w].fixed<0 && behind && r!=0) {
			sch.value[w].fixed = (Bit16s)r;
			continue;
		}
		if (r>=SCH_CR) return false;
		SchNode& n = sch_add(PPC_EXT(0, 0, 0, 444, 0), SCH_FX, 2);
		sch_use(n, w, 21);
		sch_use(n, w, 11);
		const int d = sch_def(n, 16);
		sch.value[d].fixed = (Bit16s)r;
		sch.cur[r] = (Bit16s)d;
	}
	return !sch.failed;
}

static void sch_drop_unused(Bit64u live) {
	bool carry = live>>SCH_CA & 1;
	for (int i=0;i<sch.values;i++) sch.value[i].uses = 0;
	for (int i=0;i<sch.nodes;i++) {
		const SchNode& n = sch.node[i];
		for (int u=0;u<n.uses;u++) sch.value[n.use[u]].uses++;
		for (int u=0;u<2;u++) if (n.cr_use[u]>=0) sch.value[n.cr_use[u]].uses++;
	}
	const auto needed = [](int v) {
		if (v<0) return false;
		const SchValue& s = sch.value[v];
		return s.uses>0 || (s.fixed>=0 && sch.cur[s.fixed]==v);
	};
	for (int i=sch.nodes-1;i>=0;i--) {
		SchNode& n = sch.node[i];
		if (n.kind!=SCH_PLAIN || n.mem==SCH_HOST_STORE || n.fp_def>=0 || needed(n.def) || needed(n.cr_def)) {
			if (n.carry) carry = false;
			continue;
		}
		if (n.carry && carry) { carry = false; continue; }
		n.dead = true;
		for (int u=0;u<n.uses;u++) sch.value[n.use[u]].uses--;
		for (int u=0;u<2;u++) if (n.cr_use[u]>=0) sch.value[n.cr_use[u]].uses--;
	}
}

static void sch_edge(int from,int to,Bitu latency) {
	if (from<0 || from==to) return;
	if (sch.edges>=SCH_EDGES) { sch.failed = true; return; }
	auto& e = sch.edge[sch.edges];
	e.to = (Bit16s)to;
	e.latency = (Bit8u)latency;
	e.next = sch.node[from].first_edge;
	sch.node[from].first_edge = (Bit16s)sch.edges++;
	sch.node[to].waits++;
}

static void sch_find_edges(void) {
	static Bit16s last_def[SCH_REGS],readers[SCH_REGS][SCH_NODES];
	static int reader_count[SCH_REGS];
	static Bit16s fp_last_def[SCH_FPRS],fp_readers[SCH_FPRS][SCH_NODES];
	static int fp_reader_count[SCH_FPRS];
	for (int r=0;r<SCH_FPRS;r++) {
		fp_last_def[r] = -1;
		fp_reader_count[r] = 0;
	}
	bool fixed[SCH_REGS];
	int last_check = -1;
	for (int r=0;r<SCH_REGS;r++) {
		last_def[r] = -1;
		reader_count[r] = 0;
		fixed[r] = r==SCH_CA || r==HOST_MIR(MIR_CYCLES);
	}
	for (int i=0;i<sch.values;i++) {
		const int r = sch.value[i].fixed;
		if (r>=0 && sch_temporary(r)) fixed[r] = true;
	}
	sch.edges = 0;
	for (int i=0;i<sch.nodes;i++) {
		sch.node[i].first_edge = -1;
		sch.node[i].waits = 0;
		sch.node[i].ready = 0;
	}
	const auto reads = [&](int r,int i) { sch_edge(last_def[r], i, 0); 
		if (!reader_count[r] || readers[r][reader_count[r]-1]!=i) readers[r][reader_count[r]++] = (Bit16s)i;
	};
	const auto writes = [&](int r,int i) {
		sch_edge(last_def[r], i, 0);
		for (int k=0;k<reader_count[r];k++) sch_edge(readers[r][k], i, 0);
		reader_count[r] = 0;
		last_def[r] = (Bit16s)i;
	};
	const auto fp_reads = [&](int r,int i,bool order) {
		const int d = fp_last_def[r];
		if (d>=0) sch_edge(d, i, order ? 0 : sch.node[d].latency);
		if (!fp_reader_count[r] || fp_readers[r][fp_reader_count[r]-1]!=i) fp_readers[r][fp_reader_count[r]++] = (Bit16s)i;
	};
	for (int i=0;i<sch.nodes;i++) {
		SchNode& n = sch.node[i];
		if (n.dead) continue;
		for (int u=0;u<n.fp_uses;u++) fp_reads(n.fp_use[u], i, false);
		if (n.kind==SCH_CHECKED_STORE) {
			// this one can leave the block, and the exit stores these
			const FpState& s = slow_paths[n.record].fp;
			for (int k=0;k<8;k++) if (s.dirty>>k & 1) fp_reads(s.value[k], i, true);
			if (s.compared) fp_reads(SCH_FP_CR2, i, true);
		}
		if (n.fp_def>=0) {
			const int r = n.fp_def;
			sch_edge(fp_last_def[r], i, 0);
			for (int k=0;k<fp_reader_count[r];k++) sch_edge(fp_readers[r][k], i, 0);
			fp_reader_count[r] = 0;
			fp_last_def[r] = (Bit16s)i;
		}
		for (int u=0;u<n.uses;u++) {
			const SchValue& v = sch.value[n.use[u]];
			// the check of a load only has to come behind it
			if (v.def>=0) sch_edge(v.def, i, v.check==i || n.use_shift[u]==255 ? 0 : sch.node[v.def].latency);
			if (v.check>=0) sch_edge(v.check, i, 0);
			if (v.fixed>=0 && v.check!=i) reads(v.fixed, i);
		}
		for (int u=0;u<2;u++) if (n.cr_use[u]>=0) {
			const SchValue& v = sch.value[n.cr_use[u]];
			if (v.def>=0) sch_edge(v.def, i, 1);
			if (v.fixed>=0) reads(v.fixed, i);
		}
		if (n.def>=0 && sch.value[n.def].fixed>=0) writes(sch.value[n.def].fixed, i);
		if (n.cr_def>=0 && sch.value[n.cr_def].fixed>=0) writes(sch.value[n.cr_def].fixed, i);
		// andi. and the like always change cr0
		if (n.cr_def>=0 && n.op>>26!=10 && n.op>>26!=11 && n.op>>26!=31) writes(SCH_CR, i);
		if (n.carry) writes(SCH_CA, i);
		if (n.kind!=SCH_PLAIN) {
			// the rare case changes these; and all of them stay in order
			for (int r=0;r<SCH_REGS;r++) if (fixed[r]) writes(r, i);
			if (n.kind==SCH_CHECKED_STORE) reads(HOST_MIR(MIR_EIP), i);	// the rare case stores it
			if (!dyn_linear) reads(HOST_MIR(DRC_REG_ESP), i);
			if (n.kind==SCH_CHECK) {
				const int r = sch.value[n.use[1]].fixed;
				if (r>=0 && !fixed[r]) writes(r, i);
			}
			sch_edge(last_check, i, 0);
			last_check = i;
		}
		if (n.mem==SCH_NOMEM) continue;
		const bool guest = n.mem==SCH_LOAD || n.mem==SCH_STORE, store = n.mem==SCH_STORE || n.mem==SCH_HOST_STORE;
		for (int k=0;k<i;k++) {
			const SchNode& o = sch.node[k];
			if (o.dead || o.mem==SCH_NOMEM) continue;
			if ((o.mem==SCH_LOAD || o.mem==SCH_STORE)!=guest) {
				// what belongs to the state of the guest stays on its side of a write that can leave the block
				const SchNode& h = guest ? o : n;
				if (h.mem==SCH_HOST_STORE && h.root!=SCH_STACK && (guest ? n : o).kind==SCH_CHECKED_STORE) sch_edge(k, i, 0);
				continue;
			}
			if (!store && o.mem!=SCH_STORE && o.mem!=SCH_HOST_STORE) continue;
			if (guest) {
				if (sch_overlap(n, o)) sch_edge(k, i, 0);
				continue;
			}
			if (n.root!=o.root) {
				// the stack and the tables have nothing in common with the rest
				if (n.root<=SCH_STACK || o.root<=SCH_STACK) continue;
				sch_edge(k, i, 0);
			} else if (n.root==SCH_ANYWHERE || sch_overlap(n, o)) sch_edge(k, i, store ? 0 : SCH_FORWARD);
		}
	}
	for (int i=sch.nodes-1;i>=0;i--) {
		SchNode& n = sch.node[i];
		n.priority = n.latency;
		for (int e=n.first_edge;e>=0;e=sch.edge[e].next) {
			const Bit32s p = sch.node[sch.edge[e].to].priority+sch.edge[e].latency;
			if (p>n.priority) n.priority = p;
		}
	}
}

static const Bit8u sch_pool[] = { 5,6,7,8,10,11,12,HOST_R29 };
static const Bit8u sch_cr_pool[] = { 1,3,4,5,7 };	// (6 is for code that stays as it is)

// how many registers of a kind does this node free (>0) or need (<0)?
static int sch_balance(const SchNode& n,bool cr) {
	int free = 0;
	if (cr) {
		for (int u=0;u<2;u++) if (n.cr_use[u]>=0 && sch.value[n.cr_use[u]].fixed<0 && sch.value[n.cr_use[u]].left==1) free++;
		if (n.cr_def>=0 && sch.value[n.cr_def].fixed<0) free--;
		return free;
	}
	for (int u=0;u<n.uses;u++) {
		const SchValue& v = sch.value[n.use[u]];
		int same = 0;
		bool first = true;
		for (int w=0;w<n.uses;w++) if (n.use[w]==n.use[u]) {
			same++;
			if (w<u) first = false;
		}
		if (first && v.fixed<0 && v.left==same) free++;
	}
	if (n.def>=0 && sch.value[n.def].fixed<0) free--;
	return free;
}

static int sch_find_order(int registers,bool in_order) {
	static Bit16s ready[SCH_NODES];
	int count = 0, done = 0, live = 0, live_cr = 0;
	Bit32s now = 0;
	Bitu units = 0, issued = 0;
	for (int i=0;i<sch.values;i++) sch.value[i].left = sch.value[i].uses;
	for (int i=0;i<sch.nodes;i++) if (!sch.node[i].dead && !sch.node[i].waits) ready[count++] = (Bit16s)i;
	while (count) {
		int best = -1, oldest = 0;
		for (int k=1;k<count;k++) if (ready[k]<ready[oldest]) oldest = k;
		if (in_order) {
			best = oldest;
			now = sch.node[ready[best]].ready>now ? sch.node[ready[best]].ready : now+1;
			units = issued = 0;
		}
		Bit32s soon = 0x7FFFFFFF;
		bool tight = false;
		for (int pass=0;pass<2 && best<0;pass++) {
			for (int k=0;k<count;k++) {
				const SchNode& n = sch.node[ready[k]];
				const int change = sch_balance(n, false), change_cr = sch_balance(n, true);
				// keep some for finishing what has been started
				const int limit = k==oldest ? registers : registers-2;
				if (pass) {
					if (k==oldest) best = k;
					continue;
				}
				if (((change<0 && live-change>limit) || (change_cr<0 && live_cr-change_cr>(int)sizeof(sch_cr_pool)))) {
					tight = true;
					continue;
				}
				if (n.ready<soon) soon = n.ready;
				if (n.ready>now || issued>=2 || (units>>n.unit & 1)) continue;
				if (best<0 || n.priority>sch.node[ready[best]].priority ||
					(n.priority==sch.node[ready[best]].priority && ready[k]<ready[best])) best = k;
			}
			if (best<0 && !tight) break;	// wait
			if (best<0 && soon!=0x7FFFFFFF) break;
		}
		if (best<0) {
			now = soon>now ? soon : now+1;
			units = issued = 0;
			continue;
		}
		const int i = ready[best];
		ready[best] = ready[--count];
		SchNode& n = sch.node[i];
		live -= sch_balance(n, false);
		live_cr -= sch_balance(n, true);
		for (int u=0;u<n.uses;u++) sch.value[n.use[u]].left--;
		for (int u=0;u<2;u++) if (n.cr_use[u]>=0) sch.value[n.cr_use[u]].left--;
		sch.order[done++] = (Bit16s)i;
		units |= 1u<<n.unit;
		if (n.kind>=SCH_CHECKED_STORE) units |= 1u<<SCH_BR;
		issued += n.kind>=SCH_CHECKED_STORE ? 2 : 1;
		for (int e=n.first_edge;e>=0;e=sch.edge[e].next) {
			SchNode& t = sch.node[sch.edge[e].to];
			const Bit32s at = now+sch.edge[e].latency;
			if (at>t.ready) t.ready = at;
			if (!--t.waits) ready[count++] = sch.edge[e].to;
		}
	}
	return done;
}

static INLINE Bit32u sch_field(Bit32u op,Bitu shift,int reg) {
	return (op & ~(31u<<shift)) | (Bit32u)reg<<shift;
}

// Choose the registers and write the code. false: there are not enough.
static bool sch_emit(int count) {
	Bit32u free = 0, free_cr = 0;
	for (Bit8u r : sch_pool) free |= 1u<<r;
	for (Bit8u r : sch_cr_pool) free_cr |= 1u<<r;
	free &= ~(Bit32u)sch.through;
	free_cr &= ~(Bit32u)(sch.through>>SCH_CR & 0xFF);
	for (int i=0;i<sch.values;i++) {
		SchValue& v = sch.value[i];
		v.left = v.uses;
		v.reg = -1;
		if (v.fixed<0) continue;
		v.reg = (Bit8s)(v.fixed>=SCH_CR ? v.fixed-SCH_CR : v.fixed);
		if (v.fixed>=SCH_CR) free_cr &= ~(1u<<v.reg);
		else free &= ~(1u<<v.reg);
	}
	const Bit32u all = free, all_cr = free_cr;
	Bitu pos = sch.used;
	for (int k=0;k<count;k++) {
		SchNode& n = sch.node[sch.order[k]];
		if (pos+4>sizeof(sch.out)/sizeof(sch.out[0])) return false;
		Bit32u op = n.op;
		for (int u=0;u<n.uses;u++) {
			SchValue& v = sch.value[n.use[u]];
			if (v.reg<0) return false;
			if (n.use_shift[u]!=255) op = sch_field(op, n.use_shift[u], v.reg);
			if (!--v.left && v.fixed<0) free |= 1u<<v.reg;
		}
		int cr[2] = { 0,0 };
		for (int u=0;u<2;u++) if (n.cr_use[u]>=0) {
			SchValue& v = sch.value[n.cr_use[u]];
			if (v.reg<0) return false;
			cr[u] = v.reg;
			if (!--v.left && v.fixed<0) free_cr |= 1u<<v.reg;
		}
		if (n.def>=0) {
			SchValue& v = sch.value[n.def];
			if (v.fixed<0) {
				if (!free) return false;
				v.reg = (Bit8s)__builtin_ctz(free);
				if (v.left) free &= ~(1u<<v.reg);
			}
			op = sch_field(op, n.def_shift, v.reg);
		}
		if (n.cr_def>=0) {
			SchValue& v = sch.value[n.cr_def];
			if (v.fixed<0 && (n.op>>26==10 || n.op>>26==11 || n.op>>26==31)) {
				if (!free_cr) return false;
				v.reg = (Bit8s)__builtin_ctz(free_cr);
				if (v.left) free_cr &= ~(1u<<v.reg);
			}
			if (n.op>>26==10 || n.op>>26==11 || n.op>>26==31) op = (op & ~(7u<<23)) | (Bit32u)v.reg<<23;
		}
		if (n.kind==SCH_PLAIN) {
			sch.out[pos++] = op;
			continue;
		}
		auto& slow = slow_paths[n.record];
		const Bit8u* start = decode.block->cache.start;
		slow.moved = true;
		slow.branches[0] = slow.branches[1] = 0;
		slow.save = all & ~free & ~(1u<<HOST_R29);
		slow.save_cr = all_cr & ~free_cr;
		if (n.kind==SCH_CHECK) {
			slow.branches[0] = start+pos*4;
			sch.out[pos++] = op | (Bit32u)(cr[0]*4)<<16;                // bge-
			slow.addr = (HostReg)sch.value[n.use[0]].reg;	// 1 MB less
			slow.val = (HostReg)sch.value[n.use[1]].reg;
			slow.save &= ~(1u<<slow.val);
		} else {
			if (n.cr_use[1]>=0) {
				slow.branches[0] = start+pos*4;
				sch.out[pos++] = PPC_IMM(16, 14, cr[1]*4+(n.below ? 0 : 1), 0); // bgt-, blt-
			}
			slow.branches[1] = start+pos*4;
			sch.out[pos++] = PPC_IMM(16, 14, cr[0]*4+2, 0);             // beq-
			sch.out[pos++] = op;
			slow.val = (HostReg)sch.value[n.kind==SCH_CHECKED_STORE ? n.use[0] : n.def].reg;
			if (n.kind==SCH_CHECKED_LOAD) slow.save &= ~(1u<<slow.val);
			if (!slow.is_number) slow.addr = (HostReg)sch.value[n.use[n.uses-1]].reg;
		}
		slow.back = start+pos*4;
	}
	sch.used = pos;
	return true;
}

static bool sch_stretch(Bitu from,Bitu to,int window,bool in_order) {
	sch.nodes = sch.values = sch.pages = sch.stores = sch.looks = 0;
	sch.failed = sch.rare = false;
	sch.window = window;
	for (int r=0;r<SCH_REGS;r++) sch.cur[r] = -1;
	for (Bitu i=from;i<to && !sch.failed;) {
		const int k = sch.record[i];
		if (k<0) {
			if (!sch_plain(sch.in[i++])) return false;
			continue;
		}
		const Bit8u* back = slow_paths[k].back;
		if (!dyn_linear) sch_paged(k, slow_paths[k].kind==SLOW_WRITE);
		else if (slow_paths[k].kind==SLOW_WRITE) sch_write(k);
		else sch_read(k);
		i = (Bitu)(back-decode.block->cache.start)/4;
	}
	const Bit64u live = sch.live[to];
	if (sch.failed || !sch_finish(live)) return false;
	sch_drop_unused(live);
	sch.through = live & sch.made[from];
	for (int r=0;r<SCH_REGS;r++) if (sch.cur[r]>=0) sch.through &= ~(1ull<<r);
	int registers = (int)sizeof(sch_pool);
	for (Bit8u r : sch_pool) {
		bool taken = sch.through>>r & 1;
		for (int i=0;i<sch.values && !taken;i++) taken = sch.value[i].fixed==r;
		if (taken) registers--;
	}
	sch_find_edges();
	if (sch.failed) return false;
	return sch_emit(sch_find_order(registers, in_order));
}

static INLINE Bits sch_target(Bitu i,Bit32u op) {
	const Bit32s d = op>>26==18 ? (Bit32s)(op<<6)>>6 & ~3 : (Bit32s)(Bit16s)(op&0xFFFC);
	return (Bits)i+d/4;
}

// called before the code for the rare cases is added
static void dyn_schedule(void) {
#ifdef __linux__
	static const bool off = getenv("NOSCHED")!=0;	// test builds
	if (off) return;
	// for finding the block of a fault: only the blocks FROM to TO of the run
	static const long from = getenv("SCHEDFROM") ? atol(getenv("SCHEDFROM")) : 0,to = getenv("SCHEDTO") ? atol(getenv("SCHEDTO")) : 0x7fffffff;
	static long number = 0;
	if (++number<from || number>to) return;
	if (from==to) fprintf(stderr,"block %ld at %x, %d host instructions\n",number,(unsigned)decode.code_start,(int)((cache.pos-decode.block->cache.start)/4));
#endif
	if (!dyn_flat || dyn_writes_unknown || dyn_exact[decode.code_start&4095]) return;
	const Bit32u code_end = decode.code>dyn_scanned ? decode.code : dyn_scanned;
	for (Bitu i=0;i<dyn_writes_used;i++) {
		// (with paging, the program can write through another linear address)
		Bit32u to = dyn_writes[i];
		if (paging.enabled) to = (decode.code_start&~4095u)+PAGING_GetPhysicalPage(to)-PAGING_GetPhysicalPage(decode.code_start)+(to&4095);
		if (to+4>decode.code_start && to<code_end) return;
	}
	const Bit8u* start = decode.block->cache.start;
	const Bitu count = (Bitu)(cache.pos-start)/4;
	if (count>SCH_INPUT-1) return;
	memcpy(sch.in, start, count*4);
	sch.count = count;
	for (Bitu i=0;i<=count;i++) {
		sch.label[i] = sch.inside[i] = false;
		if (i<count) {
			sch.record[i] = -1;
			sch.keep[i] = sch.guard[i] = false;
		}
	}
	for (Bitu k=0;k<slow_paths_used;k++) {
		const auto& slow = slow_paths[k];
		const Bitu back = (Bitu)(slow.back-start)/4;
		Bitu first;
		if (slow.kind==SLOW_LINEAR) first = (Bitu)(slow.branches[0]-start)/4-2;
		else if (slow.kind==SLOW_WRITE || (slow.kind==SLOW_READ && !dyn_linear)) first = slow.size>1 ? (Bitu)(slow.branches[0]-start)/4-5 : (Bitu)(slow.branches[1]-start)/4-4;
		else {
			first = (Bitu)((slow.branches[0] ? slow.branches[0] : slow.branches[1])-start)/4;
			for (Bitu i=first;i<back;i++) sch.keep[i] = true;
			sch.guard[first] = slow.kind>=SLOW_FPGUARD;
			continue;
		}
		sch.record[first] = (Bit16s)k;
		for (Bitu i=first+1;i<back;i++) sch.inside[i] = true;
	}
	for (const Bit8u* p=dyn_keep_from;p<dyn_keep_to;p+=4) sch.keep[(p-start)/4] = true;
	SchInfo f;
	for (Bitu i=0;i<count;i++) {
		const Bit32u op = sch.in[i], kind = op>>26;
		if (kind==16 || kind==18) {
			const Bits t = sch_target(i, op);
			if (t!=(Bits)i && t>=0 && t<=(Bits)count) sch.label[t] = true;
			if (!sch.inside[i]) sch.keep[i] = true;
		} else if (!sch.inside[i]) {
			if (!sch_info(op, f) || (f.tied && sch_temporary(f.def))) sch.keep[i] = true;
		}
	}

	// which temporary registers does the code behind need?
	const CacheBlockDynRec* block = decode.block;
	sch.live[count] = SCH_ALL;
	for (Bitu i=count;i-->0;) {
		const Bit32u op = sch.in[i], kind = op>>26;
		Bit64u live = sch.live[i+1];
		if (kind==18) {
			const Bits t = sch_target(i, op);
			if (op&1) live = 0xFFFFFFFF;	// parameters
			else if (t>=0 && t<=(Bits)i) live = SCH_ALL;
			else if (t>(Bits)i && t<=(Bits)count) live = sch.live[t];
			else live = (const Bit8u*)block->link_pos[0]==start+i*4 || (const Bit8u*)block->link_pos[1]==start+i*4 ? 0 : 0xFFFFFFFF;
		} else if (kind==16) {
			const Bits t = sch_target(i, op);
			if (t>(Bits)i && t<=(Bits)count) live |= sch.live[t];
			else if (!sch.inside[i] && !sch.guard[i]) live = SCH_ALL;
			live |= 1ull<<(SCH_CR+((op>>18)&7));
		} else if (kind==31 && (((op>>1)&1023)==4 || ((op>>1)&1023)==68)) {
			live |= 1ull<<((op>>16)&31) | 1ull<<((op>>11)&31);	// tw, td (test builds)
		} else if (!sch_info(op, f)) live = SCH_ALL;
		else {
			if (f.def>=0) live &= ~(1ull<<f.def);
			if (f.cr_def>=0) live &= ~(1ull<<(SCH_CR+f.cr_def));
			if (f.carry) live &= ~(1ull<<SCH_CA);
			for (int u=0;u<f.uses;u++) live |= 1ull<<f.use[u];
		}
		sch.live[i] = live;
	}
	for (Bitu i=0;i<=count;i++) sch.made[i] = 0;
	for (Bitu i=0;i<count;i++) {
		const Bit32u op = sch.in[i], kind = op>>26;
		Bit64u made = sch.made[i];
		if (kind==16 || (kind==18 && !(op&1))) {
			const Bits t = sch_target(i, op);
			if (t>(Bits)i && t<=(Bits)count) sch.made[t] |= made;
			if (kind==18) made = 0;
		} else if (kind==18) made = (made & 1ull<<HOST_R29) | 1ull<<HOST_R3;	// what a function keeps
		else if (!sch_info(op, f)) {
			if (kind!=31 || (((op>>1)&1023)!=4 && ((op>>1)&1023)!=68)) made = SCH_ALL;
		} else {
			if (f.def>=0) made |= 1ull<<f.def;
			if (f.cr_def>=0) made |= 1ull<<(SCH_CR+f.cr_def);
		}
		sch.made[i+1] |= made;
	}

	sch.used = 0;
	for (Bitu i=0;i<count;) {
		if (sch.keep[i]) {
			sch.map[i] = (Bit16s)sch.used;
			sch.out[sch.used++] = sch.in[i++];
			continue;
		}
		Bitu end = i+1;
		while (end<count && !sch.keep[end] && !sch.label[end] && (end-i<SCH_REGION || sch.inside[end])) end++;
		const Bitu used = sch.used;
		sch.map[i] = (Bit16s)used;
		bool good = false;
		sch_regions++;
		// the records of the rare cases in this stretch, for another try
		memcpy(sch.saved, slow_paths, sizeof(slow_paths[0])*slow_paths_used);
		for (int attempt=0;attempt<4;attempt++) {
			static const int window[4] = { 48,16,16,0 };
			if ((good = sch_stretch(i, end, window[attempt], attempt>=2))) break;
			memcpy(slow_paths, sch.saved, sizeof(slow_paths[0])*slow_paths_used);
			sch.used = used;
		}
		if (!good) {
			sch_failed++;
#ifdef DRC_BLOCK_LOG
			if (drc_block_log) fprintf(drc_block_log,"X %u %u %u %d\n",(unsigned)drc_blocks,(unsigned)i,(unsigned)end,(int)sch.failed);
#endif
			for (Bitu k=i;k<end;k++) {
				sch.map[k] = (Bit16s)sch.used;
				sch.out[sch.used++] = sch.in[k];
			}
		}
		i = end;
	}
	sch.map[count] = (Bit16s)sch.used;

	// everything that knows a position
	const auto moved = [start](const Bit8u* p) { return start+sch.map[(p-start)/4]*4; };
	for (Bitu i=0;i<count;i++) {
		const Bit32u op = sch.in[i], kind = op>>26;
		if (!sch.keep[i] || (kind!=16 && kind!=18)) continue;
		const Bits t = sch_target(i, op);
		if (t==(Bits)i) continue;	// not known yet
		const Bits d = t>=0 && t<=(Bits)count ? sch.map[t]-sch.map[i] : t-sch.map[i];
		const Bit32u mask = kind==18 ? 0x03FFFFFC : 0xFFFC;
		sch.out[sch.map[i]] = (op & ~mask) | ((Bit32u)(d*4) & mask);
	}
	for (Bitu k=0;k<slow_paths_used;k++) {
		auto& slow = slow_paths[k];
		if (slow.moved || slow.kind==SLOW_NONE) continue;
		// here map[] has every position, also in stretches that stayed as they were
		for (Bitu b=0;b<2;b++) if (slow.branches[b]) slow.branches[b] = moved(slow.branches[b]);
		slow.back = moved(slow.back);
	}
	for (Bitu k=0;k<used_save_info_dynrec;k++) save_info_dynrec[k].branch_pos = moved(save_info_dynrec[k].branch_pos);
	for (Bitu k=0;k<mir_branches_used;k++) {
		// (checks of memory accesses are not noted there)
		if (mir_branches[k].pos>=start && mir_branches[k].pos<cache.pos) mir_branches[k].pos = moved(mir_branches[k].pos);
	}
	for (Bitu k=0;k<2;k++) if (decode.block->link_pos[k]) decode.block->link_pos[k] = (Bit32u*)moved((const Bit8u*)decode.block->link_pos[k]);
	memcpy((void*)start, sch.out, sch.used*4);
	cache.pos = start+sch.used*4;
}
