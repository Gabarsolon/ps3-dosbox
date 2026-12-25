/*
	PowerPC backend: the registers of the x87 inside a block.

	The normal way calls a C function for each x87 instruction, and each of them
	loads and stores the top of the stack, the tags and the values. On the PPE that
	is hundreds of cycles per instruction, because a value that was just stored
	cannot be loaded again for about 50 cycles.

	In blocks for flat programs, ppc64be_x87.h translates the common instructions.
	The top of the stack is a constant there: the code is made for the value at the
	time of the translation, and the first x87 instruction of a block checks it (see
	dynrec_fpu_guard() for the other case). So every register has a fixed place in
	fpu.regs, and its value can stay in a host register. FXCH and the copies only
	change the table below. What changed is stored at the end of the block and before
	code that does not know this table.

	f14-f31 hold the values: C functions and the code for rare cases keep them.
	cr2 (kept by C functions as well) holds the result of the last comparison.
*/

enum { FP_FIRST = 14, FP_COUNT = 18 };
enum {
	FP_TAG_MEMORY = -1,	// in fpu.tags, unknown
	FP_TAG_USED = 4		// in fpu.tags, TAG_Valid or TAG_Zero
};

struct FpState {
	Bit8s value[8];		// host register with the value, or -1: in fpu.regs
	Bit8s tag[8];		// one of FPU_Tag, or see above
	Bit8u dirty;		// bit i: the value is not in fpu.regs[i]
	Bit8u tag_dirty;	// bit i: the tag is not in fpu.tags[i]
	Bit8u top,mem_top;	// now, in fpu.top
	bool compared;		// cr2 is not in the status word
};
static FpState fp;
static bool fp_known;		// the top of the stack has been checked
static bool fp_end;			// the block has to end here
static const Bit8u* fp_guard_pos;
static bool fp_guard_round;	// the rounding mode has to be the same as well
static Bitu fp_round;

enum {
	FPC_ZERO, FPC_ONE, FPC_L2T, FPC_L2E, FPC_PI, FPC_LG2, FPC_LN2,
	FPC_LIMIT_NEAREST, FPC_LIMIT32, FPC_LOW32, FPC_LIMIT64, FPC_LOW64, FP_CONSTS
};
static DYN_HOT double fp_const_values[FP_CONSTS] = {
	0.0, 1.0, L2T, L2E, PI, LG2, LN2,
	2147483647.5, 2147483648.0, -2147483648.0, 9223372036854775808.0, -9223372036854775808.0
};
static Bit8s fp_consts[FP_CONSTS];	// host registers, or -1
static int fp_next;					// where to look for a free register
static Bitu fp_slot;				// next place for moving a value between register files

// places on the stack that belong to the generated code; each use takes another one
enum { FP_SLOTS = 24 };
static INLINE Bitu fp_new_slot(void) {
	fp_slot = (fp_slot+1)%FP_SLOTS;
	return PPC_FRAME_SCRATCH+fp_slot*8;
}

static void fp_start_block(void) {
	for (int i=0;i<8;i++) fp.value[i] = fp.tag[i] = -1;
	for (int i=0;i<FP_CONSTS;i++) fp_consts[i] = -1;
	fp.dirty = fp.tag_dirty = 0;
	fp.top = fp.mem_top = (Bit8u)fpu.top;
	fp.compared = false;
	fp_known = fp_end = fp_guard_round = false;
	fp_guard_pos = 0;
	fp_round = fpu.round;
	fp_next = 0;
}

// load or store something near cpu_regs
static void fp_memory(Bitu op,int reg,const volatile void* p) {
	const Bit32s off = (Bit32s)(ppc_addr32(p)-ppc_addr32(&cpu_regs));
	if (GCC_UNLIKELY((Bit16s)off!=off)) E_Exit("DYNREC: FPU state out of range");
	IMM_OP(op, reg, FC_REGS_ADDR, off);
}

// Store everything that is only in registers. Changes r12 and nothing else.
static void fp_store(const FpState& s) {
	int last = -1;
	for (int i=0;i<8;i++) {
		// nobody reads the value of an empty register
		if ((s.dirty>>i & 1) && s.tag[i]!=TAG_Empty) fp_memory(54, s.value[i], &fpu.regs[i].d); // stfd
	}
	for (int i=0;i<8;i++) if (s.tag_dirty>>i & 1) {
		if (last!=s.tag[i]) IMM_OP(14, 12, 0, s.tag[i]);                // li r12,tag
		last = s.tag[i];
		fp_memory(36, 12, &fpu.tags[i]);                                // stw
	}
	if (s.top!=s.mem_top) {
		if (last!=s.top) IMM_OP(14, 12, 0, s.top);
		fp_memory(38, 12, &fpu.top);                                    // stb
	}
	if (s.compared) {
		cache_addd(0x7C100026 | 12u<<21 | 0x20u<<12);                   // mfocrf r12,cr2
		RLW_OP(21, 12, 12, 0, 8, 11, 0);
		IMM_OP(24, 12, 12, 1);                                          // ori r12,r12,1
		fp_memory(36, 12, &fpu.lazy_sw);
	}
}

static void fp_flush(void) {
	if (!(fp.dirty | fp.tag_dirty) && fp.top==fp.mem_top && !fp.compared) return;
	fp_store(fp);
	for (int i=0;i<8;i++) if ((fp.dirty>>i & 1) && fp.tag[i]==TAG_Empty) fp.value[i] = -1;
	fp.dirty = fp.tag_dirty = 0;
	fp.mem_top = fp.top;
	fp.compared = false;
}

// a C function has changed the registers
static void fp_forget(void) {
	for (int i=0;i<8;i++) fp.value[i] = fp.tag[i] = -1;
}

// A free host register. The ones of the current instruction are in fp_locked.
static Bit32u fp_locked;
static int fp_alloc(void) {
	Bit32u used = fp_locked;
	for (int i=0;i<8;i++) if (fp.value[i]>=0) used |= 1u<<fp.value[i];
	for (int pass=0;;pass++) {
		Bit32u all = used;
		for (int i=0;i<FP_CONSTS;i++) if (fp_consts[i]>=0) all |= 1u<<fp_consts[i];
		if (__builtin_popcount(all)<FP_COUNT) for (;;) {
			const int r = FP_FIRST+fp_next;
			fp_next = (fp_next+1)%FP_COUNT;
			if (all>>r & 1) continue;
			fp_locked |= 1u<<r;
			return r;
		}
		if (GCC_UNLIKELY(pass)) E_Exit("DYNREC: no FPU register");
		for (int i=0;i<FP_CONSTS;i++) if (fp_consts[i]>=0 && !(fp_locked>>fp_consts[i] & 1)) fp_consts[i] = -1;
	}
}

static int fp_const(int n) {
	if (fp_consts[n]<0) {
		const int r = fp_alloc();
		fp_memory(50, r, &fp_const_values[n]);                          // lfd
		fp_consts[n] = (Bit8s)r;
	}
	fp_locked |= 1u<<fp_consts[n];
	return fp_consts[n];
}

/*
	The top of the stack or the rounding mode is not what the block was made for.
	What a program sees as register 3 can be anywhere in fpu.regs, so move all of
	them until the top fits; fpu.rot_sw remembers how far. For another rounding mode
	the block has to go: returns 1, and the next one there does not depend on it.
*/
static Bit8u fp_round_changes[4096];
static Bit32u dynrec_fpu_guard(Bit32u expected,Bit32u block_address,Bit32u address) {
	FPU_Rotate((expected-fpu.top)&7);
	const Bit32u round = expected>>8;
	if (round==0xFF || round==fpu.round) return 0;
	CacheBlockDynRec * block = (CacheBlockDynRec*)(Bitu)block_address;
	fp_round_changes[address&4095] = fp_round_changes[block->page.start&4095] = 1;
	block->Clear();
	return 1;
}
