#!/usr/bin/env python3
"""Writes a DOS program (nasm source) that runs random x86 instructions and
saves all registers, flags and touched memory to a file.

  gen_cpu_test.py <seed> <16|32|flat|based|paged> <output name> [int|string|flow|fpu|pixel|video|mix]

16 = real mode, 32 = 32-bit code in protected mode, flat = 32-bit code with
segments that start at address 0; data and stack are above 1 MB then, like in
the programs of DOS extenders. based = the same with another start address of all
segments. paged = like a program made with DJGPP: the segments start at 10000000h,
paging is on, and pages of the data area are missing now and then; the handler
of the page fault brings them back. The same program is run
with the interpreter and with the recompiler; the files have to be equal.
"""
import random
import sys

seed, name = int(sys.argv[1]), sys.argv[3]
paged = sys.argv[2] == "paged"
BASE = {"based": 0x40000, "paged": 0x10000000}.get(sys.argv[2], 0)  # of the segments
flat = sys.argv[2] in ("flat", "based", "paged")
bits = 32 if flat else int(sys.argv[2])
DATA = 0x200000 if flat else 0  # where the data area starts
LOW = 0 if paged else BASE  # what to take off to get at an address below 1 MB
kind = sys.argv[4] if len(sys.argv) > 4 else "mix"
R = random.Random(seed * 1000 + bits + flat)
BLOCKS = int(sys.argv[5]) if len(sys.argv) > 5 else 80 if kind == "pixel" else 330

R32 = ["eax", "ebx", "ecx", "edx", "esi", "edi", "ebp"]
R16 = [r[1:] for r in R32]
R8 = ["al", "bl", "cl", "dl", "ah", "bh", "ch", "dh"]
REGS = {8: R8, 16: R16, 32: R32}
PTR = {8: "byte", 16: "word", 32: "dword"}
CC = ["o", "no", "c", "nc", "z", "nz", "na", "a", "s", "ns", "pe", "po", "l", "nl", "ng", "g"]
INTERESTING = [0, 1, 2, 0x7F, 0x80, 0xFF, 0x100, 0x7FFF, 0x8000, 0xFFFF, 0x10000,
               0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFF8000, 0xFFFFFF80]
label = 0


def imm(size=32):
    v = R.choice(INTERESTING) if R.random() < 0.5 else R.getrandbits(32)
    return v & ((1 << size) - 1)


def new_label():
    global label
    label += 1
    return "L%d" % label


def size():
    return R.choice([8, 16, 32])


def mem(avoid=()):
    """Returns (setup lines, address, registers used); addresses stay in 0..4095."""
    disp = R.randrange(0, 1800) + DATA
    how = R.randrange(8)
    if how == 0:
        return [], "[%d]" % disp, []
    if how <= 3 and not flat:
        base, index = R.choice([("bx", "si"), ("bx", "di"), ("bp", "si"), ("bp", "di"),
                                ("si", None), ("di", None), ("bx", None), ("bp", None)])
        lines = ["mov %s,%d" % (base, R.randrange(0, 1000))]
        if index:
            lines.append("mov %s,%d" % (index, R.randrange(0, 1000)))
        # negative displacement wraps at 64K
        if R.random() < 0.3:
            lines[0] = "mov %s,%d" % (base, 2000 + R.randrange(0, 900))
            disp = -R.randrange(1, 1900)
        seg = "ds:" if base == "bp" else ""
        a = "[%s%s%s%+d]" % (seg, base, "+" + index if index else "", disp)
        return lines, a, [base, index]
    base = R.choice(R32)
    lines = ["mov %s,%d" % (base, R.randrange(0, 600))]
    if flat and R.random() < 0.6:
        # the base holds the address
        lines = ["mov %s,%d" % (base, DATA + R.randrange(0, 600))]
        disp -= DATA
    if R.random() < 0.4:
        return lines, "[ds:%s%+d]" % (base, R.choice([disp, disp & 0x7F | disp & DATA])), [base]
    index = R.choice([r for r in R32 if r != base])
    scale = R.choice([1, 2, 4, 8])
    lines.append("mov %s,%d" % (index, R.randrange(0, 1000 // scale)))
    return lines, "[ds:%s+%s*%d+%d]" % (base, index, scale, disp), [base, index]


def rm(sz):
    if R.random() < 0.5:
        return [], R.choice(REGS[sz])
    lines, a, _ = mem()
    return lines, "%s %s" % (PTR[sz], a)


def i_alu():
    op = R.choice(["add", "or", "adc", "sbb", "and", "sub", "xor", "cmp", "test"])
    sz = size()
    form = R.randrange(4)
    if form == 0:
        return ["%s %s,%s" % (op, R.choice(REGS[sz]), R.choice(REGS[sz]))]
    if form == 1:
        l, a, _ = mem()
        return l + ["%s %s %s,%s" % (op, PTR[sz], a, R.choice(REGS[sz]))]
    if form == 2 and op != "test":
        l, a, _ = mem()
        return l + ["%s %s,%s %s" % (op, R.choice(REGS[sz]), PTR[sz], a)]
    l, d = rm(sz)
    return l + ["%s %s,%s" % (op, d, "strict %s %d" % (PTR[sz], imm(sz)) if R.random() < 0.5 else R.randrange(0, 127))]


def i_unary():
    sz = size()
    l, d = rm(sz)
    return l + ["%s %s" % (R.choice(["inc", "dec", "neg", "not"]), d)]


def i_shift():
    op = R.choice(["shl", "shr", "sar", "rol", "ror", "rcl", "rcr"])
    sz = size()
    l, d = rm(sz)
    c = R.choice(["1", "cl", str(R.randrange(0, 40))])
    return l + ["%s %s,%s" % (op, d, c)]


def i_dshift():
    # the auxiliary carry is undefined after a double shift
    return i_dshift_raw() + ["lahf", "and ah,0EFh", "sahf"]


def i_dshift_raw():
    sz = R.choice([16, 32])
    l, d = rm(sz)
    c = R.choice(["cl", str(R.randrange(0, 32))])
    # counts above the operand size are undefined
    pre = ["and cl,15"] if c == "cl" else []
    if c != "cl":
        c = str(int(c) % sz)
    return pre + l + ["%s %s,%s,%s" % (R.choice(["shld", "shrd"]), d, R.choice(REGS[sz]), c)] if c != "cl" \
        else l + ["mov cl,%d" % R.randrange(0, 16), "%s %s,%s,cl" % (R.choice(["shld", "shrd"]),
                                                                     R.choice([r for r in REGS[sz] if r[-2:] != "cx"]),
                                                                     R.choice(REGS[sz]))]


def i_mul():
    # the zero and sign flags are undefined after a multiplication
    return i_mul_raw() + ["sbb bp,bp"]


def i_mul_raw():
    sz = size()
    l, d = rm(sz)
    k = R.randrange(5)
    if k < 2:
        return l + ["%s %s" % (["mul", "imul"][k], d)]
    sz = R.choice([16, 32])
    l, d = rm(sz)
    if k == 2:
        return l + ["imul %s,%s" % (R.choice(REGS[sz]), d)]
    return l + ["imul %s,%s,%s" % (R.choice(REGS[sz]), d, R.choice([R.randrange(-128, 127), imm(sz)]))]


def i_div():
    # all flags are undefined after a division
    return i_div_raw() + ["or ax,ax"]


def i_div_raw():
    sz = size()
    a, d = {8: ("ax", None), 16: ("ax", "dx"), 32: ("eax", "edx")}[sz]
    div = {8: ["bl", "cl", "dh"], 16: ["bx", "si", "cx"], 32: ["ebx", "edi", "ecx"]}[sz]
    c = R.choice(div)
    if R.random() < 0.5:
        pre = ["mov ah,0"] if sz == 8 else ["xor %s,%s" % (d, d)]
        return ["or %s,1" % c] + pre + ["div %s" % c]
    pre = ["cbw"] if sz == 8 else ["cwd" if sz == 16 else "cdq"]
    # a positive divisor above 1 never overflows
    return ["and %s,%d" % (c, (1 << (sz - 1)) - 1), "or %s,2" % c] + pre + ["idiv %s" % c]


def i_mov():
    k = R.randrange(11)
    sz = size()
    l, a, _ = mem()
    r = R.choice(REGS[sz])
    if k == 0:
        return l + ["mov %s,%s %s" % (r, PTR[sz], a)]
    if k == 1:
        return l + ["mov %s %s,%s" % (PTR[sz], a, r)]
    if k == 2:
        return ["mov %s,%d" % (r, imm(sz))]
    if k == 3:
        return l + ["mov %s %s,%d" % (PTR[sz], a, imm(sz))]
    if k == 4:
        l, d = rm(sz)
        return l + ["xchg %s,%s" % (d, r)]
    if k == 5:
        ds, ss = R.choice([(16, 8), (32, 8), (32, 16)])
        l, d = rm(ss)
        return l + ["%s %s,%s" % (R.choice(["movzx", "movsx"]), R.choice(REGS[ds]), d)]
    if k == 6:
        return l + ["lea %s,%s" % (R.choice(R.choice([R16, R32])), a.replace("ds:", ""))]
    if k == 7:
        return [R.choice(["cbw", "cwde", "cwd", "cdq", "lahf", "sahf", "cmc", "stc", "clc", "nop"])]
    if k == 8:
        acc = {8: "al", 16: "ax", 32: "eax"}[sz]
        off = R.randrange(0, 4000) + DATA
        return [R.choice(["mov %s,[%d]" % (acc, off), "mov [%d],%s" % (off, acc)])]
    if k == 9:
        l, d = rm(8)
        return l + ["set%s %s" % (R.choice(CC), d)]
    return ["mov bx,%d" % R.randrange(0, 3000), "xlatb"] if bits == 16 else ["mov ebx,%d" % (R.randrange(0, 3000) + DATA), "xlatb"]


def i_bits():
    k = R.randrange(6)
    sz = R.choice([16, 32])
    l, d = rm(sz)
    if k == 0:
        return l + ["%s %s,%d" % (R.choice(["bt", "bts", "btr", "btc"]), d, R.randrange(0, sz))]
    if k == 1:
        return ["%s %s,%s" % (R.choice(["bt", "bts", "btr", "btc"]), R.choice(REGS[sz]), R.choice(REGS[sz]))]
    if k == 2:
        r = R.choice(REGS[sz])
        return ["or %s,%d" % (r, 1 << R.randrange(0, sz - 1)), "%s %s,%s" % (R.choice(["bsf", "bsr"]), R.choice(REGS[sz]), r),
                "setz cl", "or cl,cl"]  # only the zero flag is defined
    if k == 3:
        return ["bswap " + R.choice(R32)]
    if k == 4:
        l, a, used = mem()
        r = R.choice([x for x in R32 if x[1:] not in [u[-2:] for u in used if u]])
        r = r if sz == 32 else r[1:]
        # the bit number reaches memory around the operand
        return l + ["movsx %s,%s" % (r, R.choice(["al", "ch"])) if r[-2:] not in ("ax", "cx") else "and %s,511" % r,
                    "%s %s %s,%s" % (R.choice(["bt", "bts", "btr", "btc"]), PTR[sz], a, r)]
    return l + ["%s %s,%s" % (R.choice(["xadd", "cmpxchg"]), d, R.choice(REGS[sz]))]


def i_bcd():
    # the overflow flag (and more for some of them) is undefined afterwards
    return [R.choice(["daa", "das", "aaa", "aas", "aam", "aad", "aam 7", "aad 3"]), "sbb bp,bp"]


def i_stack():
    k = R.randrange(9)
    a, b = R.choice(R32), R.choice(R32)
    if k == 0:
        return ["push " + a, "pop " + b]
    if k == 1:
        return ["push " + a[1:], "pop " + b[1:]]
    if k == 2:
        return ["push byte %d" % R.randrange(-128, 127), "pop " + (b[1:] if bits == 16 else b)]
    if k == 3:
        return ["push dword %d" % imm(), "pop " + b]
    if k == 4:
        l, m, _ = mem()
        sz = R.choice([16, 32])
        l2, m2, _ = mem()
        return l + ["push %s %s" % (PTR[sz], m)] + l2 + ["pop %s %s" % (PTR[sz], m2)]
    if k == 5:
        return ["pusha", "popa"] if bits == 16 else ["pushad", "popad"]
    if k == 6:
        return ["enter %d,%d" % (R.randrange(0, 32), 0 if flat else R.choice([0, 0, 1])), "leave"]
    if k == 7:
        return ["push ds", "pop es"]
    return ["pushf", "popf"] if bits == 16 else ["pushfd", "popfd"]


def base(reg):
    """the code does not start at address 0 of its segment"""
    return ["add %s,[gs:codebase]" % reg] if flat else []


def forget(reg):
    """the address where DOS loads the program is not the same everywhere (nor are the flags of adding it)"""
    return ["xor %s,%s" % (reg, reg)] if flat else []


def i_mask():
    """a carry from a comparison or an addition into adc or sbb, like drawing code that collects a mask"""
    out = []
    for _ in range(R.randrange(1, 4)):
        z = R.choice([8, 8, 8, 16, 32])
        r, r2 = R.choice(REGS[z]), R.choice(REGS[z])
        z2 = R.choice([8, 8, 16, 32])
        a, b = R.choice(REGS[z2]), R.choice(REGS[z2])
        out += ["%s %s,%s" % (R.choice(["cmp", "cmp", "add", "sub"]), a, R.choice([b, str(R.choice([0xFF, 0x7F, 1, 0, 0x80]))])),
                "%s %s,%s" % (R.choice(["adc", "adc", "sbb"]), r, R.choice([r, r2, str(R.choice([0, 1, 0x7F, 0xFF]))]))]
    return out


def i_patch():
    """a loop that changes the numbers inside its own instructions, like fast drawing code"""
    if bits == 16:
        return i_alu()
    top = new_label()
    out = ["mov ecx,%d" % R.randrange(2, 9), "mov esi,%d" % (DATA + 4 * R.randrange(0, 300)), "mov edx,%d" % imm(), "jmp " + top, top + ":"]
    work = ["eax", "ebx", "edi", "ebp"]
    before, body = [], []
    for _ in range(R.randrange(1, 5)):
        l, z, r = new_label(), R.choice([8, 32, 32]), R.choice(work)
        low = R.choice(["al", "bl", "bh", "ah"])
        k = R.randrange(6)
        if k == 0:
            op = R.choice(["add", "add", "sub", "and", "or", "xor", "cmp", "adc", "sbb", "test", "mov"])
            body += ["%s %s,strict dword %d" % (op, r, imm())]
            size = 4
        elif k == 1:
            op = R.choice(["add", "sub", "and", "or", "xor", "cmp", "adc", "test", "mov"])
            body += ["%s %s,strict byte %d" % (op, low, R.randrange(256))]
            size = 1
        elif k == 2:
            body += ["%s %s,strict byte 2" % (R.choice(["shr", "shl", "sar", "ror", "rol", "shr"]), R.choice([r, "dword [esi]"]))]
            size = 1
        elif k == 3:
            op = R.choice(["add", "cmp", "mov"])
            body += ["%s dword [esi+%d],strict dword 7" % (op, 4 * R.randrange(0, 9))]
            size = 4
        else:
            # the changed address: esi, plus a small number in a register
            b = R.choice(work[:3])
            body += ["and %s,3Fh" % b]
            m = "[dword %s+%d]" % (b, DATA + 900)
            body += [R.choice(["mov %s,%s" % (low, m), "mov %s,%s" % (r, m), "add %s,%s" % (r, m), "mov %s,%s" % (m, low),
                               "movzx %s,byte %s" % (r, m), "xor %s,[dword %d]" % (r, DATA + 900)])]
            before += ["mov [gs:%s-4],esi" % l]
            size = 0
        body += [l + ":"]
        if size:
            before += ["mov [gs:%s-%d],%s" % (l, size, "edx" if size == 4 else "dl"), "rol edx,%d" % R.randrange(1, 31)]
        if R.random() < 0.3:
            body += R.choice([["adc eax,0"], ["setc bl"], ["pushfd", "pop edi", "and edi,1"]])
    return out + before + body + ["add esi,%d" % R.choice([1, 4, 4, 8]), "dec ecx", "jnz " + top, "and edi,3Fh"]


def i_missing():
    """takes pages of the data area away; the next access gets a page fault"""
    pages = ["and byte [%d],0FEh" % (0x301000 + 4 * ((DATA >> 12) + R.choice([0, 0, 0, 1, R.randrange(0, 20)]))) for _ in range(R.randrange(1, 4))]
    return pages + ["push eax", "mov eax,cr3", "mov cr3,eax", "pop eax"]


def i_flow():
    k = R.randrange(9)
    l = new_label()
    if k < 3:
        cc = R.choice(CC)
        near = "near " if R.random() < 0.5 else ""
        return ["j%s %s%s" % (cc, near, l)] + R.choice([i_alu, i_mov, i_unary])() + [l + ":"]
    if k == 3:
        c = "cx" if bits == 16 else "ecx"
        return ["mov %s,%d" % (c, R.randrange(1, 9)), l + ":"] + \
               ["add eax,%d" % imm(), "rol edx,3"] + [R.choice(["loop ", "loope ", "loopne "]) + l]
    if k == 4:
        l2 = new_label()
        body = i_alu() + [R.choice(["ret", "ret 4"])]
        push = ["push dword 5"]
        call = push + ["call " + l, "jmp " + l2, l + ":"] + body + [l2 + ":"]
        return call + (["add esp,4"] if body[-1] == "ret" else [])
    if k == 5:
        r = "bx" if bits == 16 else "ebx"
        return ["mov %s,%s" % (r, l)] + base(r) + ["jmp " + r, "inc eax", l + ":"] + forget(r)
    if k == 6:
        l2 = new_label()
        r = "si" if bits == 16 else "esi"
        return ["mov %s,%s" % (r, l)] + base(r) + ["call " + r, "jmp " + l2, l + ":", "xor edx,%d" % imm(), "ret", l2 + ":"] + forget(r)
    if k == 7:
        return ["%s %s" % ("jcxz" if R.random() < 0.5 else "jecxz", l), "inc edx", l + ":"]
    # self modifying: change the constant of the following instruction
    return ["mov byte [cs:%s+1],%d" % (l, R.randrange(256)) if bits == 16 else "mov byte [gs:%s+1],%d" % (l, R.randrange(256)),
            "jmp short " + l, l + ":", "mov al,0"]


def i_copy():
    # copies words, also onto itself
    if bits == 16:
        return i_string()
    si = R.randrange(200, 2400) + DATA
    di = R.choice([si + R.randrange(-40, 40), R.randrange(200, 2400) + DATA])
    r = R.choice(["eax", "ebx", "edx", "ebp"])
    l = new_label()
    return ["mov ecx,%d" % R.randrange(1, 90), "mov esi,%d" % si, "mov edi,%d" % di, "jmp " + l, l + ":",
            "mov %s,[esi]" % r, "add esi,4", "mov [edi],%s" % r, "add edi,4", "dec ecx", "jnz " + l]


def i_pixel():
    """a row or a column of textured pixels, then a sum over the screen"""
    l, l2, s = new_label(), new_label(), new_label()
    out = []
    src, a, step, step2 = "esi", "eax", "ebx", None
    kind = R.randrange(4)
    low = 0x80000 - LOW if R.random() < 0.1 else DATA  # a copy below 1 MB
    if kind == 0:  # two parts of one counter
        sh, bits_y = R.randrange(20, 31), R.randrange(1, 9)
        lowbit = R.randrange(4, 12)
        m = ((1 << bits_y) - 1) << lowbit
        sh2 = R.randrange(1, lowbit + 1)
        index = ["mov eax,esi", "mov edx,esi", "shr eax,%d" % sh, "and edx,%d" % m, "shr edx,%d" % sh2, "add eax,ebp"]
        load = R.choice(["mov al,[edx+eax]", "mov al,[eax+edx+%d]" % R.randrange(-90, 90)])
    elif kind == 1:  # two counters, steps from memory
        index = ["mov eax,esi", "mov edx,ebx", "shr eax,24", "shr edx,%d" % R.randrange(16, 22), "mov dl,al"]
        load = "mov al,[edx+ebp]"
        step = "[dword %d]" % (DATA + 4 * R.randrange(0, 900) + R.choice([0, 0, 1]))
        step2 = "[dword %d]" % (DATA + 4 * R.randrange(0, 900))
    elif kind == 2:  # one part
        index = ["mov eax,esi", "shr eax,%d" % R.randrange(15, 30)]
        load = "mov al,[eax+ebp]" if R.random() < 0.7 else "mov al,[ebp+eax+%d]" % R.randrange(200)
    else:
        index = ["mov edx,esi", "shr edx,%d" % R.randrange(18, 28)] + (["inc edx"] if R.random() < 0.3 else [])
        load = "mov al,[edx+ebp]"
    move = R.choice(["inc edi", "inc edi", "inc edi", "add edi,%d" % R.choice([320, 640, 4, 4096, -640]), "dec edi"])
    if kind != 1 and R.random() < 0.15:
        move = "add edi,edx" if "edx" not in " ".join(index) and "edx" not in load else move
    steps = ["add esi," + step] + (["add ebx," + step2] if step2 else [])
    if R.random() < 0.1:
        steps[0] = "add esi,%d" % imm()
    R.shuffle(steps)
    n = R.randrange(1, 260)
    # rows also behind the pattern, over the borders of pages, sometimes on the texture or the steps
    start = R.choice([DATA + 0x10000 + R.randrange(0x3000)] * 5 + [DATA + 0x10F80 + R.randrange(128), DATA + R.randrange(300, 2600)])
    if "640" in move or "4096" in move or "320" in move or "edx" in move:
        start = DATA + 0x90000 + R.randrange(0x3000)
        n = R.randrange(1, 60)
    if start < DATA + 0x10000:
        n = min(n, 200)
    hole = R.random() < 0.4
    store = R.choice(["mov [edi],al", "mov [edi],al", "mov [edi+%d],al" % R.choice([1, 5, 300])])
    if hole:
        rest = steps + [move]
        R.shuffle(rest)
        body = index + rest + [load, "test al,al", "jz short " + l2, store, l2 + ":", "dec ecx"]
    else:
        tail = [load, "dec ecx", store] if R.random() < 0.7 else [load, store, "dec ecx"]
        rest = steps + ([move] if R.random() < 0.7 else [])
        body = index + rest + tail
        if move not in rest:
            body = index + rest + [load, store, move, "dec ecx"]
    if "edx" in move:
        out.append("mov edx,%d" % R.choice([1, 3, 640, -640]))
    # a texture with holes
    out += ["mov edi,%d" % (start), "mov ecx,%d" % n, "mov esi,%d" % imm(), "mov ebp,%d" % (low + R.randrange(100, 1500))]
    if not step2:
        out.append("mov ebx,%d" % R.choice([imm(), R.randrange(1 << 22), R.randrange(1 << 26)]))
    else:
        out.append("mov ebx,%d" % imm())
    if hole:
        k = new_label()
        out += ["push edi", "mov edi,%d" % (DATA + R.randrange(100, 3000)), "mov byte [edi],0", "mov byte [edi+3],0",
                "mov dword [edi+8],0", "pop edi"]
    out += ["jmp " + l, l + ":"] + body + ["jnz " + l]
    # everything that was drawn
    first = {"inc edi": start, "dec edi": start - n - 4}.get(move, start)
    out += ["push eax", "push edx", "pushfd", "xor eax,eax"]
    if move in ("inc edi", "dec edi"):
        out += ["mov edx,%d" % ((first & ~3) - 8), "mov ecx,%d" % (n // 4 + 90), s + ":", "add eax,[edx]", "rol eax,5", "add edx,4",
                "dec ecx", "jnz " + s]
    else:
        by = {"edi,320": 320, "edi,640": 640, "di,-640": -640, "di,4096": 4096}.get(move[-7:], 0)
        if by:
            out += ["mov edx,%d" % (start - 4), "mov ecx,%d" % (n + 1), s + ":", "add eax,[edx+%d]" % R.choice([4, 8]), "rol eax,5",
                    "add eax,[edx]", "add edx,%d" % by, "dec ecx", "jnz " + s]
    return out + ["call save", "popfd", "pop edx", "pop eax"]


def i_video():
    """Drawing code with its values in registers. Every access to the video memory
    takes the way of the rare cases, and nothing may get lost there."""
    ptr = R.choice(["edi", "esi", "ebx"])
    regs = [r for r in R32 if r != ptr]
    out = ["mov %s,%d" % (ptr, 0xA0000 - LOW + R.randrange(0, 60000))]
    for _ in range(R.randrange(4, 14)):
        x, y = R.sample(regs, 2)
        sz = R.choice([8, 8, 16, 32])
        v = R.choice(R8 if sz == 8 else [r[1:] for r in regs] if sz == 16 else regs)
        if sz == 8 and v[0] == ptr[1] and ptr == "ebx":
            v = "al"
        at = "%s [%s+%d]" % (PTR[sz], ptr, R.choice([0, 0, 0x50, R.randrange(0, 4096)]))
        out += R.choice([["mov %s,%s" % (at, v)]] * 4 + [["mov %s,%s" % (v, at)], ["add %s,%s" % (at, v)],
                         ["mov %s,%s" % (x, y), "add %s,%d" % (y, imm())], ["mov %s,%s" % (x, y), "add %s,%d" % (y, imm())],
                         ["add %s,%s" % (x, y)], ["shr %s,%d" % (x, R.randrange(1, 32))], ["add %s,%d" % (ptr, R.choice([1, 4, 80, 160]))],
                         ["mov [%d],%s" % (DATA + R.randrange(0, 400) * 4, x), "mov %s,[%d]" % (y, DATA + R.randrange(0, 400) * 4)],
                         ["mov %s,[%d]" % (x, DATA + R.randrange(0, 400) * 4)]])
    return out


def i_video_string():
    """String instructions from and to the video memory, also over the end of a page."""
    n, wrap = R.randrange(1, 700), R.random() < 0.3
    video = 0xA0000 - LOW + (0x1000 * R.randrange(1, 15) - R.randrange(0, 900) if wrap else R.choice([0, 320, R.randrange(0, 60000)]))
    data = DATA + R.randrange(0, 900)
    op = R.choice(["movs", "movs", "movs", "stos"]) + R.choice("bwd")
    src, dst = R.choice([(data, video), (data, video), (video, data), (video, video + R.randrange(-9, 900))])
    n = min(n, 700 if op[-1] == "b" else 350 if op[-1] == "w" else 175)
    out = ["mov ecx,%d" % n, "mov esi,%d" % src, "mov edi,%d" % dst]
    out += ["std", "add esi,3000", "add edi,3000", "rep " + op, "cld"] if R.random() < 0.15 and dst != data else ["cld", "rep " + op]
    # look at the result
    return out + ["mov ecx,%d" % R.randrange(1, 60), "mov esi,%d" % (video + R.randrange(0, 600)), "mov edi,%d" % (DATA + 2048), "rep movsd"]


def i_string():
    sz = R.choice(["b", "w", "d"])
    op = R.choice(["movs", "stos", "lods", "cmps", "scas"])
    r = ["cx", "si", "di"] if bits == 16 else ["ecx", "esi", "edi"]
    n = R.randrange(0, 40)
    back = R.random() < 0.4
    si, di = R.randrange(200, 3000) + DATA, R.randrange(200, 3000) + DATA
    rep = R.choice(["", "rep "]) if op in ("movs", "stos", "lods") else R.choice(["", "repe ", "repne "])
    return ["mov %s,%d" % (r[0], n), "mov %s,%d" % (r[1], si), "mov %s,%d" % (r[2], di),
            "std" if back else "cld", rep + op + sz, "cld"]


def i_fpu():
    lines = ["fninit"]
    if R.random() < 0.4:
        cw = 0x37F | (R.randrange(4) << 10)
        lines += ["mov word [4000],%d" % cw, "fldcw [4000]"]
    depth = 0
    for _ in range(R.randrange(3, 9)):
        if depth < 2 or (depth < 5 and R.random() < 0.3):
            k = R.randrange(6)
            o = R.randrange(0, 200)
            if k < 2:
                lines += ["mov dword [%d],%d" % (o, imm(R.choice([8, 16, 32]))), "fild dword [%d]" % o]
            elif k == 2:
                lines += ["mov word [%d],%d" % (o, imm(16)), "fild word [%d]" % o]
            elif k == 3:
                lines += ["fld dword [fconst32%s+%d]" % ("", 4 * R.randrange(8))]
            elif k == 4:
                lines += ["fld qword [fconst64+%d]" % (8 * R.randrange(8))]
            else:
                lines += [R.choice(["fld1", "fldz", "fldpi", "fldl2e", "fldln2"])]
            depth += 1
            continue
        k = R.randrange(7)
        if k < 3:
            lines.append("%s st0,st%d" % (R.choice(["fadd", "fsub", "fsubr", "fmul"]), R.randrange(depth)))
        elif k == 3:
            lines.append("%s st%d,st0" % (R.choice(["faddp", "fsubp", "fsubrp", "fmulp"]), R.randrange(1, depth)))
            depth -= 1
        elif k == 4:
            lines.append(R.choice(["fchs", "fabs", "frndint", "fxch st1", "fld st0"]))
            depth += lines[-1] == "fld st0"
        elif k == 5:
            lines += ["fcom st1", "fnstsw ax", "and ax,4500h"]
        else:
            lines.append("fadd dword [fconst32+%d]" % (4 * R.randrange(8)))
    o = R.randrange(2, 400) * 8
    while depth:
        lines.append(R.choice(["fstp dword [%d]", "fstp qword [%d]", "fistp dword [%d]", "fistp word [%d]"]) % o)
        o += 8
        depth -= 1
    return lines


def i_fpu_moved():
    return [x.replace("]", "+%d]" % DATA) for x in i_fpu()]


SETS = {
    "int": [i_mask, i_mask, i_alu] * 6 + [i_unary] * 2 + [i_shift] * 4 + [i_dshift] + [i_mul] * 2 + [i_div] + [i_mov] * 6 + [i_bits] * 2 + [i_bcd],
    "string": [i_string] * 4 + [i_copy, i_copy, i_mov, i_alu],
    "flow": [i_patch, i_patch, i_flow] * 5 + [i_stack] * 3 + [i_alu, i_mov],
    "fpu": [i_fpu] * 3 + [i_alu],
}
if flat:
    SETS["fpu"] = [i_fpu_moved] * 3 + [i_alu]
SETS["pixel"] = [i_pixel] * 5 + [i_alu] if flat else SETS["int"]
SETS["video"] = [i_video] * 5 + [i_video_string] * 2 + [i_alu] if flat else SETS["int"]
SETS["mix"] = SETS["int"] + SETS["string"] + SETS["flow"] + SETS["fpu"]

p = print
p("; seed %d, %d bit, %s" % (seed, bits, kind))
p("""cpu 586
org 100h
bits 16
start:
%s  mov ax,cs
  add ax,1000h
  mov [cs:dataseg],ax
  mov ds,ax
  mov es,ax
  mov fs,ax
  ; fill the data area with a pattern
  xor di,di
  mov eax,12345678h
fill:
  mov [di],eax
  imul eax,eax,1103515245
  add eax,12345
  add di,4
  cmp di,1000h
  jne fill
  mov si,constants
  mov di,1000h
  mov cx,96
  cld
  cs rep movsb
  mov word [cs:outptr],2000h
""" % ("  mov ax,%dh\n  int 10h\n" % (13 if seed % 2 else 12) if kind == "video" else ""))
p("fconst32 equ 1000h\nfconst64 equ 1020h")
if bits == 16:
    p("  call tests\n  call tests\n  jmp finish\ntests:")
else:
    p("""  cli
  xor eax,eax
  mov ax,cs
  mov [cs:realcs],ax
  mov [cs:back+3],ax
  shl eax,4
  mov ebx,eax
  %macro setbase 1
  mov [cs:%1+2],ax
  push eax
  shr eax,16
  mov [cs:%1+4],al
  pop eax
  %endmacro
  mov [cs:realbase],eax
  mov [cs:codebase],eax
%s  setbase d_code32
  setbase d_code16
  setbase d_self
  setbase d_stack
  add eax,10000h
  setbase d_data
  lea eax,[ebx+gdt]
  mov [cs:gdtr+2],eax
  o32 lgdt [cs:gdtr]
  mov [cs:savesp],sp
  mov eax,cr0
  or al,1
  mov cr0,eax
  jmp 08h:pm
bits 32
pm:
  mov ax,10h
  mov ds,ax
  mov es,ax
  mov fs,ax
  mov ax,20h
  mov gs,ax
  mov ax,28h
  mov ss,ax
  movzx esp,sp
  call tests
  call tests
  jmp 18h:pm16
bits 16
pm16:
  mov ax,30h
  mov ds,ax
  mov es,ax
  mov fs,ax
  mov gs,ax
  mov ss,ax
  mov eax,cr0
  and al,0FEh
  mov cr0,eax
back:
  jmp 0:real
real:
  mov ax,cs
  mov ss,ax
  mov sp,[cs:savesp]
  sti
  jmp finish
bits 32
tests:""".replace("%s", "  sub dword [cs:codebase],%d\n" % LOW if LOW else ""))
START = STOP = ""
if paged:
    # 4 MB at 0 and at 10000000h; the page tables are at 300000h
    START = """  mov ax,48h
  mov ds,ax
  mov edi,300000h
  mov ecx,1024
.dir:
  mov dword [edi],0
  add edi,4
  dec ecx
  jnz .dir
  mov dword [300000h],301007h
  mov dword [300100h],301007h
  mov eax,7
  mov ecx,1024
.table:
  mov [edi],eax
  add edi,4
  add eax,1000h
  dec ecx
  jnz .table
  mov eax,fault
  add eax,[gs:codebase]
  mov [gs:idt+14*8],ax
  shr eax,16
  mov [gs:idt+14*8+6],ax
  mov eax,idt
  add eax,[gs:realbase]
  mov [gs:idtr+2],eax
  lidt [gs:idtr]
  mov eax,300000h
  mov cr3,eax
  mov eax,cr0
  or eax,80000000h
  mov cr0,eax
  jmp short .on
.on:
"""
    STOP = """  mov eax,cr0
  and eax,7FFFFFFFh
  mov cr0,eax
  jmp short .off
.off:
  lidt [gs:realidt]
"""
if flat:
    # from here on the segments start at 0; the results still go to the old data area
    p("""  pushad
  in al,92h
  or al,2
  out 92h,al
%s  mov ax,40h
  mov ds,ax
  mov es,ax
  xor esi,esi
  mov edi,200000h
  mov ecx,1040h/4
  cld
  fs rep movsd
  popad
  mov [gs:savedesp],esp
  mov ax,ss
  mov ss,[gs:flatdata]
  mov esp,230000h
  push eax
  mov eax,flatcode
  add eax,[gs:codebase]
  push dword 38h
  push eax
  retf
flatcode:
  call flattests
  mov esi,200000h
  xor edi,edi
  mov ecx,2000h/4
  mov ax,10h
  mov es,ax
  cld
  rep movsd
  pop eax
  mov ss,ax
  mov esp,[gs:savedesp]
  mov ax,10h
  mov ds,ax
  jmp 08h:flatdone
flatdone:
%s  ret
savedesp dd 0
flatdata dw 40h
flattests:""" % (START, STOP))
    if kind == "pixel":
        p("  mov esi,200000h\n  mov edi,%d\n  mov ecx,400h\n  cld\n  rep movsd" % (0x80000 - LOW))
for b in range(BLOCKS):
    p("; block %d" % b)
    for r in R32:
        p("  mov %s,%d" % (r, imm()))
    p("  push %s %d" % ("word" if bits == 16 else "dword", R.getrandbits(12) & 0x8D5 | 2))
    p("  popf" if bits == 16 else "  popfd")
    for _ in range(R.randrange(1, 5)):
        for line in (i_missing if paged and R.random() < 0.15 else R.choice(SETS[kind]))():
            p("  " + line)
    p("  call save")
p("  ret")
s = "cs" if bits == 16 else "gs"
a = "bx" if bits == 16 else "ebx"
p("""save:
  pushfd
  pushad
  mov ebp,esp
  xor ebx,ebx
  mov bx,[%s:outptr]""" % s)
for i in range(9):
    # esp (offset 12) is left out: it holds the stack pointer of pushad
    p("  mov eax,[ss:ebp+%d]" % (i * 4))
    if i == 8:
        p("  and eax,0CD5h")
    p("  mov [fs:%s+%d],eax" % (a, i * 4))
p("""  add bx,36
  mov [%s:outptr],bx
  popad
  popfd
  ret""" % s)
p("""bits 16
finish:
  push cs
  pop ds
  mov ah,3Ch
  xor cx,cx
  mov dx,filename
  int 21h
  mov bx,ax
  mov cx,[outptr]
  mov ds,[dataseg]
  xor dx,dx
  mov ah,40h
  int 21h
  mov ah,3Eh
  int 21h
  mov ax,4C00h
  int 21h
filename db "%s.OUT",0
dataseg dw 0
outptr dw 0
realcs dw 0
realbase dd 0
codebase dd 0
savesp dw 0
align 4
constants:
  dd 1.0,-2.5,3.25,1000.0,0.1,-0.001,65536.5,7.0
  dq 1.5,-0.25,123456.789,3.0,-1e10,0.333333,2.0,-7.75""" % name)
if bits == 32:
    p("""align 8
gdt:
  dq 0
d_code32: dw 0FFFFh,0
  db 0,9Ah,0CFh,0
d_data: dw 0FFFFh,0
  db 0,92h,0CFh,0
d_code16: dw 0FFFFh,0
  db 0,9Ah,0,0
d_self: dw 0FFFFh,0
  db 0,92h,0CFh,0
d_stack: dw 0FFFFh,0
  db 0,92h,0CFh,0
d_real: dw 0FFFFh,0
  db 0,92h,0,0
  dq %s
  dq %s
  dq 00CF92000000FFFFh
gdtr: dw 79
  dd 0""" % tuple("0%02XCF%02X%06XFFFFh" % (BASE >> 24, a, BASE & 0xFFFFFF) for a in (0x9A, 0x92)))
if paged:
    p("""align 8
idt:
  times 14 dq 0
  dw 0,38h,8E00h,0
idtr: dw 14*8+7
  dd 0
realidt: dw 3FFh
  dd 0
bits 32
fault:
  push eax
  mov eax,cr2
  shr eax,12
  and eax,3FFh
  or byte [%d+eax*4],1
  pop eax
  add esp,4
  iretd""" % 0x301000)
