"""The two 6809-family CPUs of the Ajax board, described once: the Konami 052001 (main CPU) and the HD6309E (sub CPU,
run in its 6809 emulation mode as Ajax never sets native mode).

One table per CPU gives, for every opcode, its addressing mode, its C body (on the helpers of runtime/m6x09_ops.h and
runtime/konami_ops.h / hd6309_ops.h), its cycles and how it changes the flow. From that one table this module emits:

* the reference interpreter of the CPU (``interpreter()``): decodes at run time, then runs the same body;
* a native step for a decoded instruction (``Instruction.native_body()``): the operands, branch targets and addressing
  arithmetic are folded into constants, then the same body runs.

Both forms therefore share their semantics; the verify pass of the pipeline checks the folding (native against
``--reference``). Opcode maps, addressing modes, flag rules and cycle counts follow MAME's m6809 family
(src/devices/cpu/m6809: konami.lst, hd6309.lst, base6x09.lst; BSD-3-Clause, Nathan Woods, Olivier Galibert); every
memory access and dead cycle of MAME's microcode is one cycle here too.
"""
from __future__ import annotations

from dataclasses import dataclass, field

# ------------------------------------------------------------------ opcode descriptions


@dataclass(frozen=True)
class Op:
    name: str
    mode: str      # inh | imm8 | imm16 | idx | dir | ext | rel8 | rel16 | pb (a postbyte operand read like imm8)
    body: str      # C on: c, ea, IMM8, IMM16, TARGET; RD/WR/RD16/WR16
    cycles: int    # opcode fetch(es), operand reads/writes and dead cycles; the addressing mode's cycles are added
    flow: str = 'next'   # next | branch | bra | call | jmp | jsr | stop | pull | tfr | kexg


def _val8(mode):
    return 'IMM8' if mode == 'imm8' else 'RD(ea)'


def _val16(mode):
    return 'IMM16' if mode == 'imm16' else 'RD16(ea)'


REG8 = {'a': 'c->a', 'b': 'c->b'}
REG16 = {'d': 'M_D(c)', 'x': 'c->x', 'y': 'c->y', 'u': 'c->u', 's': 'c->s'}


def _store16(reg, value):
    return f'm_setd(c, {value});' if reg == 'd' else f'{REG16[reg]} = {value};'


ALU8 = {'ADD': 'c->{r} = m_add8(c, c->{r}, {v});', 'ADC': 'c->{r} = m_adc8(c, c->{r}, {v});',
        'SUB': 'c->{r} = m_sub8(c, c->{r}, {v});', 'SBC': 'c->{r} = m_sbc8(c, c->{r}, {v});',
        'AND': 'c->{r} = m_and8(c, c->{r}, {v});', 'BIT': '(void)m_and8(c, c->{r}, {v});',
        'EOR': 'c->{r} = m_eor8(c, c->{r}, {v});', 'OR': 'c->{r} = m_or8(c, c->{r}, {v});',
        'CMP': '(void)m_sub8(c, c->{r}, {v});', 'LD': 'c->{r} = m_ld8(c, {v});'}
RMW8 = ('NEG', 'COM', 'LSR', 'ROR', 'ASR', 'ASL', 'ROL', 'DEC', 'INC')
CONDITIONS = ('1', 'C_HI(c)', 'C_CC(c)', 'C_NE(c)', 'C_VC(c)', 'C_PL(c)', 'C_GE(c)', 'C_GT(c)')
BRANCH_NAMES = ('BRA', 'BHI', 'BCC', 'BNE', 'BVC', 'BPL', 'BGE', 'BGT', 'BRN', 'BLS', 'BCS', 'BEQ', 'BVS', 'BMI',
                'BLT', 'BLE')


def _rmw8_reg(op, r):
    if op == 'TST':
        return f'm_tst8(c, c->{r});'
    if op == 'CLR':
        return f'c->{r} = m_clr8(c);'
    return f'c->{r} = m_{op.lower()}8(c, c->{r});'


def _rmw8_mem(op):
    if op == 'TST':
        return 'm_tst8(c, RD(ea));'
    if op == 'CLR':
        return '(void)RD(ea); WR(ea, m_clr8(c));'
    return f'{{ uint8_t t = RD(ea); WR(ea, m_{op.lower()}8(c, t)); }}'


def _branch(index, long):
    cond = CONDITIONS[index & 7]
    if index & 8:
        cond = '0' if cond == '1' else f'!{cond}'
    taken = 'c->pc = TARGET; c->icount -= 1;' if long else 'c->pc = TARGET;'
    if cond == '1':
        return taken, 'bra'
    if cond == '0':
        return '(void)TARGET;', 'next'
    return f'if ({cond}) {{ {taken} }}', 'branch'


def konami_ops() -> dict[int, Op]:
    """The Konami 052001 opcode map (MAME konami.lst). The CPU has a single opcode page; most memory forms take the
    Konami postbyte (``idx``), which also covers direct and extended addressing."""
    t: dict[int, Op] = {}
    for n, (reg, body) in enumerate((('x', 'c->x = m_lea_xy(c, ea);'), ('y', 'c->y = m_lea_xy(c, ea);'),
                                     ('u', 'c->u = ea;'), ('s', 'c->s = ea;'))):
        t[0x08 + n] = Op('LEA' + reg.upper(), 'idx', body, 2)
    t[0x0C] = Op('PSHS', 'pb', 'm_pshs(c, IMM8);', 5)
    t[0x0D] = Op('PSHU', 'pb', 'm_pshu(c, IMM8);', 5)
    t[0x0E] = Op('PULS', 'pb', 'm_puls(c, IMM8);', 5, 'pull')
    t[0x0F] = Op('PULU', 'pb', 'm_pulu(c, IMM8);', 5, 'pull')
    for base, name in ((0x10, 'LD'), (0x14, 'ADD'), (0x18, 'ADC'), (0x1C, 'SUB'), (0x20, 'SBC'), (0x24, 'AND'),
                       (0x28, 'BIT'), (0x2C, 'EOR'), (0x30, 'OR'), (0x34, 'CMP')):
        for k, (reg, mode) in enumerate((('a', 'imm8'), ('b', 'imm8'), ('a', 'idx'), ('b', 'idx'))):
            t[base + k] = Op(name + reg.upper(), mode, ALU8[name].format(r=reg, v=_val8(mode)), 2)
    t[0x38] = Op('SETLN', 'imm8', '(void)IMM8;', 2)
    t[0x39] = Op('SETLN', 'idx', '(void)RD(ea);', 2)
    t[0x3A] = Op('STA', 'idx', 'WR(ea, m_ld8(c, c->a));', 2)
    t[0x3B] = Op('STB', 'idx', 'WR(ea, m_ld8(c, c->b));', 2)
    t[0x3C] = Op('ANDCC', 'imm8', 'c->cc &= IMM8;', 3)
    t[0x3D] = Op('ORCC', 'imm8', 'c->cc |= IMM8;', 3)
    t[0x3E] = Op('EXG', 'pb', 'k_exgtfr(c, IMM8);', 4, 'kexg')
    t[0x3F] = Op('TFR', 'pb', 'k_exgtfr(c, IMM8);', 4, 'kexg')
    for n, reg in enumerate('dxyus'):
        for k, mode in enumerate(('imm16', 'idx')):
            t[0x40 + 2 * n + k] = Op('LD' + reg.upper(), mode, _store16(reg, f'm_ld16(c, {_val16(mode)})'), 3)
    for n, reg in enumerate('dxyus'):
        for k, mode in enumerate(('imm16', 'idx')):
            t[0x4A + 2 * n + k] = Op('CMP' + reg.upper(), mode, f'(void)m_sub16(c, {REG16[reg]}, {_val16(mode)});', 4)
    for k, mode in enumerate(('imm16', 'idx')):
        t[0x54 + k] = Op('ADDD', mode, f'm_setd(c, m_add16(c, M_D(c), {_val16(mode)}));', 4)
        t[0x56 + k] = Op('SUBD', mode, f'm_setd(c, m_sub16(c, M_D(c), {_val16(mode)}));', 4)
    for n, reg in enumerate('dxyus'):
        t[0x58 + n] = Op('ST' + reg.upper(), 'idx', f'WR16(ea, m_ld16(c, {REG16[reg]}));', 3)
    for n in range(16):
        index = (n & 7) | (8 if n >= 8 else 0)
        short = 0x60 + (n & 7) + (0x10 if n >= 8 else 0)
        body, flow = _branch(index, False)
        t[short] = Op(BRANCH_NAMES[index], 'rel8', body, 3, flow)
        body, flow = _branch(index, True)
        t[short + 8] = Op('L' + BRANCH_NAMES[index], 'rel16', body, 4, flow)
    for base, op in ((0x80, 'CLR'), (0x83, 'COM'), (0x86, 'NEG'), (0x89, 'INC'), (0x8C, 'DEC'), (0x90, 'TST'),
                     (0x93, 'LSR'), (0x96, 'ROR'), (0x99, 'ASR'), (0x9C, 'ASL'), (0xA0, 'ROL')):
        t[base] = Op(op + 'A', 'inh', _rmw8_reg(op, 'a'), 2)
        t[base + 1] = Op(op + 'B', 'inh', _rmw8_reg(op, 'b'), 2)
        t[base + 2] = Op(op, 'idx', _rmw8_mem(op), 4)
    t[0x8F] = Op('RTS', 'inh', 'm_rts(c);', 5, 'stop')
    t[0x9F] = Op('RTI', 'inh', 'm_rti(c);', 3, 'stop')
    for n, op in enumerate(('lsr', 'ror', 'asr', 'asl', 'rol')):
        t[0xA3 + n] = Op(op.upper() + 'W', 'idx', f'{{ uint16_t t = RD16(ea); WR16(ea, m_{op}16(c, t)); }}', 6)
    t[0xA8] = Op('JMP', 'idx', 'c->pc = ea;', 1, 'jmp')
    t[0xA9] = Op('JSR', 'idx', 'm_jsr(c, ea);', 5, 'jsr')
    t[0xAA] = Op('BSR', 'rel8', 'm_jsr(c, TARGET);', 7, 'call')
    t[0xAB] = Op('LBSR', 'rel16', 'm_jsr(c, TARGET);', 9, 'call')
    t[0xAC] = Op('DBJNZ', 'rel8', 'c->b = m_dec8nzv(c, c->b); if (C_NE(c)) c->pc = TARGET;', 4, 'branch')
    t[0xAD] = Op('DXJNZ', 'rel8', 'c->x = m_dec16nzv(c, c->x); if (C_NE(c)) c->pc = TARGET;', 4, 'branch')
    t[0xAE] = Op('NOP', 'inh', '', 2)
    t[0xB0] = Op('ABX', 'inh', 'c->x = (uint16_t)(c->x + c->b);', 3)
    t[0xB1] = Op('DAA', 'inh', 'm_daa(c);', 2)
    t[0xB2] = Op('SEX', 'inh', 'm_sex(c);', 2)
    t[0xB3] = Op('MUL', 'inh', 'm_mul(c);', 11)
    t[0xB4] = Op('LMUL', 'inh', 'k_lmul(c);', 22)
    t[0xB5] = Op('DIVX', 'inh', 'k_divx(c);', 11)
    t[0xB6] = Op('BMOVE', 'inh', 'k_bmove(c);', 1)
    t[0xB7] = Op('MOVE', 'inh', 'k_move(c);', 3)
    for n, op in enumerate(('lsr', 'ror', 'asr', 'asl', 'rol')):
        t[0xB8 + 2 * n] = Op(op.upper() + 'D', 'imm8', f'm_setd(c, k_{op}n(c, M_D(c), IMM8));', 2)
        t[0xB9 + 2 * n] = Op(op.upper() + 'W', 'idx', f'{{ uint8_t n = c->a; uint16_t t = RD16(ea); '
                                                       f'WR16(ea, k_{op}n(c, t, n)); }}', 5)
    t[0xC2] = Op('CLRD', 'inh', 'm_setd(c, m_clr16(c));', 2)
    t[0xC3] = Op('CLRW', 'idx', 'WR16(ea, m_clr16(c));', 4)
    t[0xC4] = Op('NEGD', 'inh', 'm_setd(c, m_neg16(c, M_D(c)));', 2)
    t[0xC5] = Op('NEGW', 'idx', '{ uint16_t t = RD16(ea); WR16(ea, m_neg16(c, t)); }', 6)
    t[0xC6] = Op('INCD', 'inh', 'm_setd(c, m_inc16(c, M_D(c)));', 2)
    t[0xC7] = Op('INCW', 'idx', '{ uint16_t t = RD16(ea); WR16(ea, m_inc16(c, t)); }', 6)
    t[0xC8] = Op('DECD', 'inh', 'm_setd(c, m_dec16(c, M_D(c)));', 2)
    t[0xC9] = Op('DECW', 'idx', '{ uint16_t t = RD16(ea); WR16(ea, m_dec16(c, t)); }', 6)
    t[0xCA] = Op('TSTD', 'inh', 'm_tst16(c, M_D(c));', 2)
    t[0xCB] = Op('TSTW', 'idx', 'm_tst16(c, RD16(ea));', 5)
    t[0xCC] = Op('ABSA', 'inh', 'c->a = m_abs8(c, c->a);', 1)
    t[0xCD] = Op('ABSB', 'inh', 'c->b = m_abs8(c, c->b);', 1)
    t[0xCE] = Op('ABSD', 'inh', 'm_setd(c, m_abs16(c, M_D(c)));', 1)
    t[0xCF] = Op('BSET', 'inh', 'k_bset(c);', 1)
    t[0xD0] = Op('BSETW', 'inh', 'k_bsetw(c);', 1)
    return t


def hd6309_ops() -> dict[int, Op]:
    """The HD6309 in 6809 emulation mode: the 6809 opcode set on pages 0, 0x10 and 0x11 (keys 0x00-0xff, 0x10xx,
    0x11xx). 6309-only opcodes are left out: they reach the interpreter's illegal-opcode trap, which reports them."""
    t: dict[int, Op] = {}
    mem_modes = ((0x00, 'dir'), (0x60, 'idx'), (0x70, 'ext'))
    rmw = {0x0: 'NEG', 0x3: 'COM', 0x4: 'LSR', 0x6: 'ROR', 0x7: 'ASR', 0x8: 'ASL', 0x9: 'ROL', 0xA: 'DEC', 0xC: 'INC',
           0xD: 'TST', 0xF: 'CLR'}
    for low, op in rmw.items():
        for base, mode in mem_modes:
            t[base + low] = Op(op, mode, _rmw8_mem(op), 4)
        t[0x40 + low] = Op(op + 'A', 'inh', _rmw8_reg(op, 'a'), 2)
        t[0x50 + low] = Op(op + 'B', 'inh', _rmw8_reg(op, 'b'), 2)
    for base, mode in mem_modes:
        t[base + 0xE] = Op('JMP', mode, 'c->pc = ea;', 1, 'jmp')
    t[0x12] = Op('NOP', 'inh', '', 2)
    t[0x13] = Op('SYNC', 'inh', 'c->sync = 1;', 2)
    t[0x16] = Op('LBRA', 'rel16', 'c->pc = TARGET; c->icount -= 1;', 4, 'bra')
    t[0x17] = Op('LBSR', 'rel16', 'm_jsr(c, TARGET);', 9, 'call')
    t[0x19] = Op('DAA', 'inh', 'm_daa(c);', 2)
    t[0x1A] = Op('ORCC', 'imm8', 'c->cc |= IMM8;', 3)
    t[0x1C] = Op('ANDCC', 'imm8', 'c->cc &= IMM8;', 3)
    t[0x1D] = Op('SEX', 'inh', 'm_sex(c);', 2)
    t[0x1E] = Op('EXG', 'pb', 'h_exg(c, IMM8);', 8, 'tfr')
    t[0x1F] = Op('TFR', 'pb', 'h_tfr(c, IMM8);', 6, 'tfr')
    for n in range(16):
        index = (n >> 1) | (8 if n & 1 else 0)
        body, flow = _branch(index, False)
        t[0x20 + n] = Op(BRANCH_NAMES[index], 'rel8', body, 3, flow)
        if n >= 1:
            body, flow = _branch(index, True)
            t[0x1000 + 0x20 + n] = Op('L' + BRANCH_NAMES[index], 'rel16', body, 5, flow)
    t[0x30] = Op('LEAX', 'idx', 'c->x = m_lea_xy(c, ea);', 2)
    t[0x31] = Op('LEAY', 'idx', 'c->y = m_lea_xy(c, ea);', 2)
    t[0x32] = Op('LEAS', 'idx', 'c->s = ea;', 2)
    t[0x33] = Op('LEAU', 'idx', 'c->u = ea;', 2)
    t[0x34] = Op('PSHS', 'pb', 'm_pshs(c, IMM8);', 5)
    t[0x35] = Op('PULS', 'pb', 'm_puls(c, IMM8);', 5, 'pull')
    t[0x36] = Op('PSHU', 'pb', 'm_pshu(c, IMM8);', 5)
    t[0x37] = Op('PULU', 'pb', 'm_pulu(c, IMM8);', 5, 'pull')
    t[0x39] = Op('RTS', 'inh', 'm_rts(c);', 5, 'stop')
    t[0x3A] = Op('ABX', 'inh', 'c->x = (uint16_t)(c->x + c->b);', 3)
    t[0x3B] = Op('RTI', 'inh', 'm_rti(c);', 3, 'stop')
    t[0x3C] = Op('CWAI', 'imm8', 'h_cwai(c, IMM8);', 4)
    t[0x3D] = Op('MUL', 'inh', 'm_mul(c);', 11)
    t[0x3F] = Op('SWI', 'inh', 'h_swi(c, 0xfffa, CC_I | CC_F);', 1, 'stop')
    t[0x103F] = Op('SWI2', 'inh', 'h_swi(c, 0xfff4, 0);', 2, 'stop')
    t[0x113F] = Op('SWI3', 'inh', 'h_swi(c, 0xfff2, 0);', 2, 'stop')
    page_modes = ((0x00, None), (0x10, 'dir'), (0x20, 'idx'), (0x30, 'ext'))
    for reg_base, reg in ((0x80, 'a'), (0xC0, 'b')):
        for low, name in ((0x0, 'SUB'), (0x1, 'CMP'), (0x2, 'SBC'), (0x4, 'AND'), (0x5, 'BIT'), (0x6, 'LD'),
                          (0x8, 'EOR'), (0x9, 'ADC'), (0xA, 'OR'), (0xB, 'ADD')):
            for col, mode in page_modes:
                mode = mode or 'imm8'
                t[reg_base + col + low] = Op(name + reg.upper(), mode, ALU8[name].format(r=reg, v=_val8(mode)), 2)
        for col, mode in page_modes[1:]:
            t[reg_base + col + 0x7] = Op('ST' + reg.upper(), mode, f'WR(ea, m_ld8(c, c->{reg}));', 2)

    def word(op, prefix, reg, body_of, cycles, store=False):
        for col, mode in page_modes:
            if store and mode is None:
                continue
            mode = mode or 'imm16'
            body = body_of(mode)
            t[prefix + op + col] = Op(reg, mode, body, cycles + (1 if prefix else 0))

    word(0x83, 0, 'SUBD', lambda m: f'm_setd(c, m_sub16(c, M_D(c), {_val16(m)}));', 4)
    word(0x8C, 0, 'CMPX', lambda m: f'(void)m_sub16(c, c->x, {_val16(m)});', 4)
    word(0x8E, 0, 'LDX', lambda m: f'c->x = m_ld16(c, {_val16(m)});', 3)
    word(0x8F, 0, 'STX', lambda m: 'WR16(ea, m_ld16(c, c->x));', 3, store=True)
    word(0xC3, 0, 'ADDD', lambda m: f'm_setd(c, m_add16(c, M_D(c), {_val16(m)}));', 4)
    word(0xCC, 0, 'LDD', lambda m: f'm_setd(c, m_ld16(c, {_val16(m)}));', 3)
    word(0xCD, 0, 'STD', lambda m: 'WR16(ea, m_ld16(c, M_D(c)));', 3, store=True)
    word(0xCE, 0, 'LDU', lambda m: f'c->u = m_ld16(c, {_val16(m)});', 3)
    word(0xCF, 0, 'STU', lambda m: 'WR16(ea, m_ld16(c, c->u));', 3, store=True)
    word(0x83, 0x1000, 'CMPD', lambda m: f'(void)m_sub16(c, M_D(c), {_val16(m)});', 4)
    word(0x8C, 0x1000, 'CMPY', lambda m: f'(void)m_sub16(c, c->y, {_val16(m)});', 4)
    word(0x8E, 0x1000, 'LDY', lambda m: f'c->y = m_ld16(c, {_val16(m)});', 3)
    word(0x8F, 0x1000, 'STY', lambda m: 'WR16(ea, m_ld16(c, c->y));', 3, store=True)
    word(0xCE, 0x1000, 'LDS', lambda m: f'c->s = m_ld16(c, {_val16(m)});', 3)
    word(0xCF, 0x1000, 'STS', lambda m: 'WR16(ea, m_ld16(c, c->s));', 3, store=True)
    word(0x83, 0x1100, 'CMPU', lambda m: f'(void)m_sub16(c, c->u, {_val16(m)});', 4)
    word(0x8C, 0x1100, 'CMPS', lambda m: f'(void)m_sub16(c, c->s, {_val16(m)});', 4)
    t[0x8D] = Op('BSR', 'rel8', 'm_jsr(c, TARGET);', 7, 'call')
    for col, mode in page_modes[1:]:
        t[0x9D + col - 0x10] = Op('JSR', mode, 'm_jsr(c, ea);', 5, 'jsr')
    return t


# ------------------------------------------------------------------ CPUs


@dataclass(frozen=True)
class Cpu:
    name: str            # 'kon' | 'h63'
    title: str
    ops: dict = field(compare=False)

    def opcode(self, fetch, pc):
        """(table key, opcode bytes) at pc, or (None, n)."""
        op = fetch(pc)
        if self.name == 'h63' and op in (0x10, 0x11):
            op2 = fetch((pc + 1) & 0xffff)
            return (op << 8) | op2, 2
        return op, 1


KONAMI = Cpu('kon', 'Konami 052001', konami_ops())
HD6309 = Cpu('h63', 'HD6309E', hd6309_ops())

# Konami indexed postbyte (MAME konami.lst INDEXED): `m_opcode & 0xF7` picks the mode, bit 3 is indirection. The
# base register comes from bits 4-6 (2 X, 3 Y, 5 U, 6 S, 7 PC).
K_REG = {0x20: 'c->x', 0x30: 'c->y', 0x50: 'c->u', 0x60: 'c->s', 0x70: 'c->pc'}
H_REG = {0x00: 'c->x', 0x20: 'c->y', 0x40: 'c->u', 0x60: 'c->s'}


@dataclass
class Instruction:
    """One decoded instruction at a CPU address (its bytes are known: ROM)."""
    cpu: Cpu
    pc: int
    key: int
    op: Op
    length: int
    ea_code: str            # C computing `ea` (may change registers: auto-increment), or ''
    ea_cycles: int
    imm: int | None
    target: int | None      # branch target, or a constant effective address for jmp/jsr
    raw: bytes

    @property
    def next(self):
        return (self.pc + self.length) & 0xffff

    def native_body(self) -> str:
        parts = [f'c->pc = 0x{self.next:04x}; c->icount -= {self.op.cycles + self.ea_cycles};']
        if self.op.mode in ('imm8', 'pb'):
            parts.append(f'const uint8_t IMM8 = 0x{self.imm:02x};')
        elif self.op.mode == 'imm16':
            parts.append(f'const uint16_t IMM16 = 0x{self.imm:04x};')
        elif self.op.mode in ('rel8', 'rel16'):
            parts.append(f'const uint16_t TARGET = 0x{self.target:04x};')
        if self.ea_code:
            parts.append(self.ea_code)
        parts.append(self.op.body)
        return ' '.join(parts)

    def successors(self) -> tuple[list[int], list[int]]:
        """(code addresses this instruction can continue at, subroutine entries it calls)."""
        flow, nxt = self.op.flow, self.next
        if flow == 'next':
            return [nxt], []
        if flow == 'branch':
            return [nxt, self.target], []
        if flow == 'bra':
            return [self.target], []
        if flow == 'call':
            return [nxt], [self.target]
        if flow == 'jmp':
            return ([self.target] if self.target is not None else []), []
        if flow == 'jsr':
            return [nxt], ([self.target] if self.target is not None else [])
        if flow == 'pull':
            return ([] if self.imm & 0x80 else [nxt]), []
        if flow == 'tfr':        # 6809 TFR/EXG: register 5 is PC
            writes_pc = (self.imm & 0x0f) == 5 or (self.key == 0x1E and (self.imm >> 4) == 5)
            return ([] if writes_pc else [nxt]), []
        if flow == 'kexg':       # Konami EXG/TFR: register 7 is PC; bit 7 of the postbyte says TFR
            writes_pc = ((self.imm >> 4) & 7) == 7 or (not self.imm & 0x80 and (self.imm & 7) == 7)
            return ([] if writes_pc else [nxt]), []
        return [], []


def _konami_indexed(fetch, at):
    """(C code, cycles, bytes used, constant address or None) of a Konami postbyte at `at`, or None when the native
    form would differ from the interpreter (a PC-based auto-increment or an unknown postbyte)."""
    pb = fetch(at)
    used, indirect, mode = 1, pb & 0x08, pb & 0xF7
    reg = K_REG.get(pb & 0x70)
    after_pb = (at + 1) & 0xffff
    const = None
    if mode == 0x07:
        const = (fetch(after_pb) << 8) | fetch((after_pb + 1) & 0xffff)
        code, cyc, used = f'uint16_t ea = 0x{const:04x};', 3, 3
    elif mode in (0x20, 0x30, 0x50, 0x60, 0x21, 0x31, 0x51, 0x61, 0x22, 0x32, 0x52, 0x62, 0x23, 0x33, 0x53, 0x63):
        step = (1, 2, -1, -2)[mode & 3]
        if step > 0:
            code = f'uint16_t ea = {reg}; {reg} = (uint16_t)({reg} + {step});'
        else:
            code = f'{reg} = (uint16_t)({reg} - {-step}); uint16_t ea = {reg};'
        cyc = 2 if abs(step) == 1 else 3
    elif mode in (0x24, 0x34, 0x54, 0x64, 0x74):
        off = fetch(after_pb)
        off = off - 256 if off & 0x80 else off
        used = 2
        if pb & 0x70 == 0x70:
            const = (after_pb + off) & 0xffff
            code = f'uint16_t ea = 0x{const:04x};'
        else:
            code = f'uint16_t ea = (uint16_t)({reg} + {off});'
        cyc = 3
    elif mode in (0x25, 0x35, 0x55, 0x65, 0x75):
        off = (fetch(after_pb) << 8) | fetch((after_pb + 1) & 0xffff)
        used = 3
        if pb & 0x70 == 0x70:
            const = (after_pb + off) & 0xffff
            code = f'uint16_t ea = 0x{const:04x};'
        else:
            code = f'uint16_t ea = (uint16_t)({reg} + 0x{off:04x});'
        cyc = 4
    elif mode in (0x26, 0x36, 0x56, 0x66, 0x76):
        if pb & 0x70 == 0x70:
            const = after_pb
            code = f'uint16_t ea = 0x{const:04x};'
        else:
            code = f'uint16_t ea = {reg};'
        cyc = 1
    elif mode == 0xC4:
        code, cyc, used = f'uint16_t ea = (uint16_t)((c->dp << 8) | 0x{fetch(after_pb):02x});', 2, 2
    elif mode in (0xA0, 0xB0, 0xD0, 0xE0, 0xF0, 0xA1, 0xB1, 0xD1, 0xE1, 0xF1, 0xA7, 0xB7, 0xD7, 0xE7, 0xF7):
        base = f'0x{after_pb:04x}' if pb & 0x70 == 0x70 else reg
        add = {0: '(int8_t)c->a', 1: '(int8_t)c->b', 7: '(int16_t)M_D(c)'}[mode & 0x07]
        code, cyc = f'uint16_t ea = (uint16_t)({base} + {add});', 2
    else:
        return None
    if mode in (0x70, 0x71, 0x72, 0x73):
        return None              # auto-increment of PC: left to the interpreter
    if indirect:
        code += ' ea = RD16(ea);'
        cyc += 3
        const = None
    return code, cyc + 1, used, const


def _hd6309_indexed(fetch, at, pc_end_of):
    """The 6809 postbyte in the HD6309's emulation mode. `pc_end_of(n)` gives the PC after n extra bytes (PC-relative
    offsets count from the end of the instruction)."""
    pb = fetch(at)
    reg = H_REG[pb & 0x60]
    if not pb & 0x80:
        off = pb & 0x1f
        off = off - 32 if off & 0x10 else off
        return f'uint16_t ea = (uint16_t)({reg} + {off});', 3, 1, None
    low, indirect = pb & 0x0f, pb & 0x10
    b1, b2 = fetch((at + 1) & 0xffff), fetch((at + 2) & 0xffff)
    const = None
    if low == 0x0 and not indirect:
        code, cyc, used = f'uint16_t ea = {reg}; {reg} = (uint16_t)({reg} + 1);', 4, 1
    elif low == 0x1:
        code, cyc, used = f'uint16_t ea = {reg}; {reg} = (uint16_t)({reg} + 2);', 5, 1
    elif low == 0x2 and not indirect:
        code, cyc, used = f'{reg} = (uint16_t)({reg} - 1); uint16_t ea = {reg};', 4, 1
    elif low == 0x3:
        code, cyc, used = f'{reg} = (uint16_t)({reg} - 2); uint16_t ea = {reg};', 5, 1
    elif low == 0x4:
        code, cyc, used = f'uint16_t ea = {reg};', 2, 1
    elif low == 0x5:
        code, cyc, used = f'uint16_t ea = (uint16_t)({reg} + (int8_t)c->b);', 3, 1
    elif low == 0x6:
        code, cyc, used = f'uint16_t ea = (uint16_t)({reg} + (int8_t)c->a);', 3, 1
    elif low == 0x8:
        off = b1 - 256 if b1 & 0x80 else b1
        code, cyc, used = f'uint16_t ea = (uint16_t)({reg} + {off});', 3, 2
    elif low == 0x9:
        code, cyc, used = f'uint16_t ea = (uint16_t)({reg} + 0x{(b1 << 8) | b2:04x});', 6, 3
    elif low == 0xB:
        code, cyc, used = f'uint16_t ea = (uint16_t)({reg} + M_D(c));', 6, 1
    elif low == 0xC:
        off = b1 - 256 if b1 & 0x80 else b1
        const = (pc_end_of(2) + off) & 0xffff
        code, cyc, used = f'uint16_t ea = 0x{const:04x};', 3, 2
    elif low == 0xD:
        const = (pc_end_of(3) + ((b1 << 8) | b2)) & 0xffff
        code, cyc, used = f'uint16_t ea = 0x{const:04x};', 7, 3
    elif low == 0xF and indirect and not pb & 0x60:
        const = (b1 << 8) | b2
        code, cyc, used = f'uint16_t ea = 0x{const:04x};', 4, 3
    else:
        return None              # 6309-only (E/F/W) or undefined postbytes: interpreter
    if indirect:
        code += ' ea = RD16(ea);'
        cyc += 3
        const = None
    return code, cyc, used, const


def decode(cpu: Cpu, fetch, pc: int) -> Instruction | None:
    """Decode the instruction at pc; None when it has no translation (unknown opcode or addressing form)."""
    key, size = cpu.opcode(fetch, pc)
    op = cpu.ops.get(key)
    if op is None:
        return None
    at = (pc + size) & 0xffff
    ea_code, ea_cycles, imm, target, used = '', 0, None, None, 0
    if op.mode in ('imm8', 'pb'):
        imm, used = fetch(at), 1
    elif op.mode == 'imm16':
        imm, used = (fetch(at) << 8) | fetch((at + 1) & 0xffff), 2
    elif op.mode == 'rel8':
        off = fetch(at)
        used = 1
        target = (at + 1 + (off - 256 if off & 0x80 else off)) & 0xffff
    elif op.mode == 'rel16':
        used = 2
        target = (at + 2 + ((fetch(at) << 8) | fetch((at + 1) & 0xffff))) & 0xffff
    elif op.mode == 'dir':
        used, ea_cycles = 1, 2
        ea_code = f'uint16_t ea = (uint16_t)((c->dp << 8) | 0x{fetch(at):02x});'
    elif op.mode == 'ext':
        used, ea_cycles = 2, 3
        target = (fetch(at) << 8) | fetch((at + 1) & 0xffff)
        ea_code = f'uint16_t ea = 0x{target:04x};'
    elif op.mode == 'idx':
        if cpu is KONAMI:
            found = _konami_indexed(fetch, at)
        else:
            found = _hd6309_indexed(fetch, at, lambda n: (at + n) & 0xffff)
        if found is None:
            return None
        ea_code, ea_cycles, used, target = found
    length = size + used
    if op.flow not in ('jmp', 'jsr') and op.mode not in ('rel8', 'rel16'):
        target = None
    raw = bytes(fetch((pc + n) & 0xffff) for n in range(length))
    return Instruction(cpu, pc, key, op, length, ea_code, ea_cycles, imm, target, raw)


# ------------------------------------------------------------------ the reference interpreters


def _interp_case(cpu: Cpu, key: int, op: Op) -> str:
    lines = []
    if op.mode in ('imm8', 'pb'):
        lines.append('const uint8_t IMM8 = RD(c->pc); c->pc++;')
    elif op.mode == 'imm16':
        lines.append('const uint16_t IMM16 = RD16(c->pc); c->pc += 2;')
    elif op.mode == 'rel8':
        lines.append('const uint8_t off = RD(c->pc); c->pc++; const uint16_t TARGET = (uint16_t)(c->pc + (int8_t)off);')
    elif op.mode == 'rel16':
        lines.append('const uint16_t off = RD16(c->pc); c->pc += 2; const uint16_t TARGET = (uint16_t)(c->pc + off);')
    elif op.mode == 'dir':
        lines.append('uint16_t ea = (uint16_t)((c->dp << 8) | RD(c->pc)); c->pc++; c->icount -= 2;')
    elif op.mode == 'ext':
        lines.append('uint16_t ea = RD16(c->pc); c->pc += 2; c->icount -= 3;')
    elif op.mode == 'idx':
        lines.append(f'uint16_t ea; if (!{cpu.name}_indexed(c, &ea)) {{ {cpu.name}_illegal(c, 0x{key:x}); break; }}')
    lines.append(f'c->icount -= {op.cycles};')
    if op.body:
        lines.append(op.body)
    return f'    case 0x{key & 0xff:02X}: {{ /* {op.name} */ ' + ' '.join(lines) + ' } break;\n'


KONAMI_INDEXED_C = r'''
/* Konami postbyte (MAME konami.lst INDEXED); returns 0 for a postbyte MAME logs as invalid (EA 0, no cycles). */
static int kon_indexed(M6x09 *c, uint16_t *ea)
{
    const uint8_t pb = RD(c->pc); c->pc++;
    uint16_t *r = NULL, t = 0;
    switch (pb & 0x70) { case 0x20: r = &c->x; break; case 0x30: r = &c->y; break; case 0x50: r = &c->u; break;
                         case 0x60: r = &c->s; break; case 0x70: r = &c->pc; break; default: break; }
    int cyc = 1;
    switch (pb & 0xF7) {
    case 0x07: t = RD16(c->pc); c->pc += 2; cyc += 3; break;
    case 0x20: case 0x30: case 0x50: case 0x60: case 0x70: t = *r; *r += 1; cyc += 2; break;
    case 0x21: case 0x31: case 0x51: case 0x61: case 0x71: t = *r; *r += 2; cyc += 3; break;
    case 0x22: case 0x32: case 0x52: case 0x62: case 0x72: *r -= 1; t = *r; cyc += 2; break;
    case 0x23: case 0x33: case 0x53: case 0x63: case 0x73: *r -= 2; t = *r; cyc += 3; break;
    case 0x24: case 0x34: case 0x54: case 0x64: case 0x74: { uint16_t base = *r; int8_t o = (int8_t)RD(c->pc); c->pc++;
        t = (uint16_t)(base + o); cyc += 3; } break;
    case 0x25: case 0x35: case 0x55: case 0x65: case 0x75: { uint16_t base = *r; uint16_t o = RD16(c->pc); c->pc += 2;
        t = (uint16_t)(base + o); cyc += 4; } break;
    case 0x26: case 0x36: case 0x56: case 0x66: case 0x76: t = *r; cyc += 1; break;
    case 0xC4: t = (uint16_t)((c->dp << 8) | RD(c->pc)); c->pc++; cyc += 2; break;
    case 0xA0: case 0xB0: case 0xD0: case 0xE0: case 0xF0: t = (uint16_t)(*r + (int8_t)c->a); cyc += 2; break;
    case 0xA1: case 0xB1: case 0xD1: case 0xE1: case 0xF1: t = (uint16_t)(*r + (int8_t)c->b); cyc += 2; break;
    case 0xA7: case 0xB7: case 0xD7: case 0xE7: case 0xF7: t = (uint16_t)(*r + (int16_t)M_D(c)); cyc += 2; break;
    default: *ea = 0; c->icount -= cyc; return 1;
    }
    if (pb & 0x08) { t = RD16(t); cyc += 3; }
    *ea = t; c->icount -= cyc;
    return 1;
}
'''

HD6309_INDEXED_C = r'''
/* The 6809 postbyte in the HD6309's emulation mode (MAME hd6309.lst INDEXED, native mode off). The 6309-only
 * forms (E, F, W) are taken too; an undefined postbyte returns 0 (the illegal-opcode trap). */
static int h63_indexed(M6x09 *c, uint16_t *ea)
{
    const uint8_t pb = RD(c->pc); c->pc++;
    uint16_t *r = (pb & 0x60) == 0x00 ? &c->x : (pb & 0x60) == 0x20 ? &c->y : (pb & 0x60) == 0x40 ? &c->u : &c->s;
    uint16_t t;
    int cyc = 1;
    if (!(pb & 0x80)) {
        int o = pb & 0x0f; if (pb & 0x10) o -= 16;
        *ea = (uint16_t)(*r + o); c->icount -= cyc + 2; return 1;
    }
    switch (pb & 0x7f) {
    case 0x00: case 0x20: case 0x40: case 0x60: t = *r; *r += 1; cyc += 3; break;
    case 0x01: case 0x21: case 0x41: case 0x61: case 0x11: case 0x31: case 0x51: case 0x71: t = *r; *r += 2; cyc += 4; break;
    case 0x02: case 0x22: case 0x42: case 0x62: *r -= 1; t = *r; cyc += 3; break;
    case 0x03: case 0x23: case 0x43: case 0x63: case 0x13: case 0x33: case 0x53: case 0x73: *r -= 2; t = *r; cyc += 4; break;
    case 0x04: case 0x24: case 0x44: case 0x64: case 0x14: case 0x34: case 0x54: case 0x74: t = *r; cyc += 1; break;
    case 0x05: case 0x25: case 0x45: case 0x65: case 0x15: case 0x35: case 0x55: case 0x75: t = (uint16_t)(*r + (int8_t)c->b); cyc += 2; break;
    case 0x06: case 0x26: case 0x46: case 0x66: case 0x16: case 0x36: case 0x56: case 0x76: t = (uint16_t)(*r + (int8_t)c->a); cyc += 2; break;
    case 0x08: case 0x28: case 0x48: case 0x68: case 0x18: case 0x38: case 0x58: case 0x78:
        t = (uint16_t)(*r + (int8_t)RD(c->pc)); c->pc++; cyc += 2; break;
    case 0x09: case 0x29: case 0x49: case 0x69: case 0x19: case 0x39: case 0x59: case 0x79:
        t = RD16(c->pc); c->pc += 2; t = (uint16_t)(*r + t); cyc += 5; break;
    case 0x0B: case 0x2B: case 0x4B: case 0x6B: case 0x1B: case 0x3B: case 0x5B: case 0x7B: t = (uint16_t)(*r + M_D(c)); cyc += 5; break;
    case 0x0C: case 0x2C: case 0x4C: case 0x6C: case 0x1C: case 0x3C: case 0x5C: case 0x7C: {
        int8_t o = (int8_t)RD(c->pc); c->pc++; t = (uint16_t)(c->pc + o); cyc += 2; } break;
    case 0x0D: case 0x2D: case 0x4D: case 0x6D: case 0x1D: case 0x3D: case 0x5D: case 0x7D: {
        uint16_t o = RD16(c->pc); c->pc += 2; t = (uint16_t)(c->pc + o); cyc += 6; } break;
    case 0x1F: case 0x3F: case 0x5F: case 0x7F: t = RD16(c->pc); c->pc += 2; cyc += 3; break;
    case 0x07: case 0x27: case 0x47: case 0x67: case 0x17: case 0x37: case 0x57: case 0x77: t = (uint16_t)(*r + (int8_t)c->e); cyc += 2; break;
    case 0x0A: case 0x2A: case 0x4A: case 0x6A: case 0x1A: case 0x3A: case 0x5A: case 0x7A: t = (uint16_t)(*r + (int8_t)c->f); cyc += 2; break;
    case 0x0E: case 0x2E: case 0x4E: case 0x6E: case 0x1E: case 0x3E: case 0x5E: case 0x7E: t = (uint16_t)(*r + M_W(c)); cyc += 5; break;
    case 0x0F: case 0x10: t = M_W(c); cyc += 1; break;
    case 0x2F: case 0x30: t = RD16(c->pc); c->pc += 2; t = (uint16_t)(M_W(c) + t); cyc += 7; break;
    case 0x4F: case 0x50: t = M_W(c); m_setw(c, (uint16_t)(t + 2)); cyc += 4; break;
    case 0x6F: case 0x70: m_setw(c, (uint16_t)(M_W(c) - 2)); t = M_W(c); cyc += 4; break;
    default: return 0;
    }
    if (pb & 0x10) { t = RD16(t); cyc += 3; }
    *ea = t; c->icount -= cyc;
    return 1;
}
'''


def interpreter(cpu: Cpu) -> str:
    """C source of the CPU's reference interpreter: `<cpu>_interp_one(c)` runs one instruction (no interrupt check)."""
    out = [f'/* Generated by ajaxrecomp (m6x09.py): the {cpu.title} reference interpreter. Never edit. */\n',
           f'#include "{cpu.name}_cpu.h"\n',
           KONAMI_INDEXED_C if cpu is KONAMI else HD6309_INDEXED_C]
    pages = {}
    for key, op in cpu.ops.items():
        pages.setdefault(key >> 8, {})[key] = op
    out.append(f'void {cpu.name}_interp_one(M6x09 *c)\n{{\n    const uint8_t op = RD(c->pc); c->pc++;\n')
    if cpu is HD6309:
        for page in (0x10, 0x11):
            out.append(f'    if (op == 0x{page:02X}) {{\n        const uint8_t op2 = RD(c->pc); c->pc++;\n'
                       '        switch (op2) {\n')
            for key in sorted(pages.get(page, {})):
                out.append('    ' + _interp_case(cpu, key, pages[page][key]))
            out.append(f'        default: c->icount -= 2; {cpu.name}_illegal(c, (uint16_t)(0x{page:02X}00 | op2)); break;\n'
                       '        }\n        return;\n    }\n')
    out.append('    switch (op) {\n')
    for key in sorted(pages.get(0, {})):
        out.append(_interp_case(cpu, key, pages[0][key]))
    out.append(f'    default: c->icount -= 1; {cpu.name}_illegal(c, op); break;\n    }}\n}}\n')
    text = ''.join(out)
    # the opcode fetch's own cycle is part of every Op.cycles; prefixed pages charge their second fetch above
    return text
