"""Native code for the Ajax board: the main (Konami 052001) and sub (HD6309E) CPUs, and the Z80.

The two 6809-family CPUs are translated per instruction from one opcode table (m6x09.py) that also writes their
reference interpreters, so a native step and the interpreter charge the same cycles and touch the bus in the same
order. Code is found by recursive traversal from the reset/interrupt vectors through every branch, call and constant
jump; a jump from fixed ROM into a banked window is followed into every bank. Code reached only through computed
jumps (tables, RTS tricks) runs on the interpreter until a refine pass reports it, and the reported ROM offsets become
traversal roots of the next generation.

Steps are keyed by ROM region offset: every region offset belongs to exactly one CPU address (fixed ROM, or one
window address of one bank), so a step never needs a guard. The Z80 sound ROM is translated at every byte position
(toaplanrecomp's z80_aot, from the pinned geolith Z80 core).
"""
from __future__ import annotations

import hashlib
from pathlib import Path

from . import m6x09
from .common import write_changed
from .z80_aot import opcode_key

PREFIX = 'rr_ajax'
CHUNK = 1500                     # steps per generated C file


class CodeMap:
    """A CPU's ROM region and its window: offset <-> (address, bank)."""

    def __init__(self, cpu: m6x09.Cpu, rom: bytes):
        self.cpu, self.rom = cpu, rom

    # main: fixed 0x8000-0xffff = region offset; window 0x6000-0x7fff, banks 0-3 at n*0x2000, 4-11 at 0x10000+...
    # sub: fixed 0xa000-0xffff = region 0x12000+; window 0x8000-0x9fff, banks 0-8 at n*0x2000
    def offset(self, address: int, bank: int | None) -> int | None:
        if self.cpu is m6x09.KONAMI:
            if address >= 0x8000:
                return address
            if 0x6000 <= address < 0x8000 and bank is not None:
                return (bank * 0x2000 if bank < 4 else 0x10000 + (bank - 4) * 0x2000) + address - 0x6000
            return None
        if address >= 0xa000:
            return 0x12000 + address - 0xa000
        if 0x8000 <= address < 0xa000 and bank is not None:
            return bank * 0x2000 + address - 0x8000
        return None

    def location(self, offset: int) -> tuple[int, int | None]:
        """(address, bank) of a region offset; bank None in fixed ROM."""
        if self.cpu is m6x09.KONAMI:
            if 0x8000 <= offset < 0x10000:
                return offset, None
            bank = offset // 0x2000 if offset < 0x8000 else 4 + (offset - 0x10000) // 0x2000
            return 0x6000 + (offset & 0x1fff), bank
        if offset >= 0x12000:
            return 0xa000 + offset - 0x12000, None
        return 0x8000 + (offset & 0x1fff), offset // 0x2000

    @property
    def banks(self) -> range:
        return range(12) if self.cpu is m6x09.KONAMI else range(9)

    def is_window(self, address: int) -> bool:
        return (0x6000 <= address < 0x8000) if self.cpu is m6x09.KONAMI else (0x8000 <= address < 0xa000)

    def vectors(self) -> list[int]:
        def word(a):
            return (self.rom[self.offset(a, None)] << 8) | self.rom[self.offset(a + 1, None)]
        addresses = (0xfff6, 0xfff8, 0xfffa, 0xfffc, 0xfffe) if self.cpu is m6x09.KONAMI else range(0xfff0, 0x10000, 2)
        return [word(a) for a in addresses]


class _OutOfRom(Exception):
    pass


def traverse(code: CodeMap, roots: list[tuple[int, int | None]]) -> dict[int, m6x09.Instruction]:
    """Region offset -> decoded instruction, for everything reachable from the roots."""
    seen: dict[int, m6x09.Instruction] = {}
    rejected: set[int] = set()
    work = list(roots)
    while work:
        address, bank = work.pop()
        offset = code.offset(address, bank)
        if offset is None:
            if bank is None and code.is_window(address):
                work.extend((address, b) for b in code.banks)
            continue
        if offset in seen or offset in rejected:
            continue

        def fetch(a, bank=bank):
            o = code.offset(a & 0xffff, bank)
            if o is None:
                raise _OutOfRom()
            return code.rom[o]
        try:
            instruction = m6x09.decode(code.cpu, fetch, address)
        except _OutOfRom:
            instruction = None
        if instruction is None:
            rejected.add(offset)
            continue
        seen[offset] = instruction
        following, calls = instruction.successors()
        for target in following + calls:
            # inside a bank a window target stays in that bank; from fixed ROM it may be any bank
            work.append((target, bank if bank is not None and code.is_window(target) else None))
    return seen


def generate_cpu(project: Path, code: CodeMap, extra_offsets=()) -> dict:
    """Write <cpu>_interp.c, the step chunks and <cpu>_steps_index.c."""
    cpu = code.cpu
    roots = [(v, None) for v in code.vectors()]
    for offset in extra_offsets:
        if type(offset) is int and 0 <= offset < len(code.rom):
            roots.append(code.location(offset))
    found = traverse(code, roots)
    write_changed(project / f'{cpu.name}_interp.c', m6x09.interpreter(cpu))
    offsets = sorted(found)
    steps = project / 'steps'
    names = {}
    chunks = [offsets[i:i + CHUNK] for i in range(0, len(offsets), CHUNK)]
    for index, chunk in enumerate(chunks):
        body = [f'/* Generated by ajaxrecomp (codegen.py): {cpu.title} native steps. Never edit. */\n',
                f'#include "{cpu.name}_cpu.h"\n']
        for offset in chunk:
            ins = found[offset]
            name = f'{cpu.name}_s{offset:05x}'
            names[offset] = name
            bank = '' if code.location(offset)[1] is None else f' bank {code.location(offset)[1]}'
            body.append(f'/* {ins.pc:04x}{bank}: {ins.op.name} {ins.raw.hex()} */\n'
                        f'void {name}(M6x09 *c) {{ {ins.native_body()} }}\n')
        write_changed(steps / f'{cpu.name}_steps_{index:03d}.c', ''.join(body))
    for stale in steps.glob(f'{cpu.name}_steps_*.c'):
        if int(stale.stem.rsplit('_', 1)[1]) >= len(chunks):
            stale.unlink()
    index_c = [f'/* Generated by ajaxrecomp (codegen.py): {cpu.title} native step index. Never edit. */\n',
               f'#include "{cpu.name}_cpu.h"\n']
    index_c += [f'void {names[o]}(M6x09 *c);\n' for o in offsets]
    index_c.append(f'AjaxStep const {cpu.name}_native[0x{len(code.rom):x}] = {{\n')
    index_c += [f'    [0x{o:05x}] = {names[o]},\n' for o in offsets]
    index_c.append('};\n')
    write_changed(project / f'{cpu.name}_steps_index.c', ''.join(index_c))
    return {'instructions': len(found), 'roots': len(roots), 'chunks': len(chunks),
            'rom_sha256': hashlib.sha256(code.rom).hexdigest()}


def generate_z80(project: Path, z80_source: str, audio: bytes) -> dict:
    """Every byte position of the sound ROM (toaplanrecomp's toaplan_codegen.generate_z80, no RAM variants)."""
    from .z80_aot import Emitter
    emitter = Emitter(z80_source)
    window = audio + audio[:3]
    mapping, keys = [None] * len(audio), set()
    for offset in range(len(audio)):
        key = opcode_key(window[offset:offset + 4])
        mapping[offset] = key
        if key is not None:
            keys.add(key)
    ordered = sorted(keys)
    indices = {key: index + 1 for index, key in enumerate(ordered)}
    functions, entries = [], []
    for index, (mask, raw) in enumerate(ordered):
        body = emitter.emit(raw)
        if 'exec_opcode' in body:
            raise ValueError('Runtime Z80 opcode dispatch leaked into AOT.')
        functions.append(f'static unsigned {PREFIX}_z80_op_{index}(z80 *z) {{unsigned cyc=0;\n{body}\nreturn cyc;}}\n')
        entries.append('{' + str(mask) + ',{' + ','.join(map(str, raw)) + f'}},{PREFIX}_z80_op_{index}' + '}')
    generated = ('/* Generated static Z80 bodies from the pinned core; notices embedded. */\n' + ''.join(functions) +
                 f'static const RrAjaxZ80Step {PREFIX}_z80_entries[]={{\n' + ',\n'.join(entries) + '\n};\n' +
                 f'static const uint16_t {PREFIX}_z80_map[{len(audio)}]={{' +
                 ','.join(str(indices.get(key, 0)) for key in mapping) + '};\n' +
                 f'''static const RrAjaxZ80Step *{PREFIX}_z80_native_lookup(uint32_t offset) {{
    unsigned index=offset<{len(audio)}u?{PREFIX}_z80_map[offset]:0;
    return index?&{PREFIX}_z80_entries[index-1]:NULL;
}}
''')
    write_changed(project / 'ajax_z80_steps.inc', generated)
    return {'audio_sha256': hashlib.sha256(audio).hexdigest(), 'structural_bodies': len(ordered),
            'translated_positions': sum(key is not None for key in mapping)}


def generate(project: Path, regions: dict, z80_source: str, observations: dict | None = None) -> dict:
    observations = observations or {}
    return {'schema': 1,
            'main': generate_cpu(project, CodeMap(m6x09.KONAMI, regions['maincpu']), observations.get('main', ())),
            'sub': generate_cpu(project, CodeMap(m6x09.HD6309, regions['sub']), observations.get('sub', ())),
            'z80': generate_z80(project, z80_source, regions['audiocpu'])}
