#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Byte-level identical-code proof. No skeleton mode and no cached hash is proof.

Only instruction operand fields proven to be relocations may differ. Unknown targets, incomplete decoding,
changed literals, changed chunk boundaries and ambiguous mappings all return not identical.
"""
import bisect
import hashlib
import struct
from collections import Counter

import capstone
from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_OP_REG, X86_REG_RIP


def owner(exe, rva):
    """Containment, never the study's nearest preceding start (which includes gaps/data)."""
    if not hasattr(exe, '_proof_ranges'):
        exe._proof_ranges = sorted((b, e, f) for f, rs in exe.funcs.items() for b, e in rs)
        exe._proof_starts = [b for b, _, _ in exe._proof_ranges]
    i = bisect.bisect_right(exe._proof_starts, rva) - 1
    return exe._proof_ranges[i][2] if i >= 0 and rva < exe._proof_ranges[i][1] else None


def section(exe, at):
    return next((n for n, (b, size) in exe.sections.items() if b <= at < b + size), None)


def reg32(cs, r):
    name = cs.reg_name(r)
    aliases = dict(zip(('eax', 'ebx', 'ecx', 'edx', 'esi', 'edi', 'ebp', 'esp'),
                       ('rax', 'rbx', 'rcx', 'rdx', 'rsi', 'rdi', 'rbp', 'rsp')))
    return aliases.get(name, name[:-1] if name.startswith('r') and name.endswith('d') else name)


def displacement_width(ins):
    # Capstone 5 under-reports disp32 as disp16 on 0x66-prefixed SSE instructions. Read the encoded field extent,
    # as exeinfo.disasm does, rather than masking two bytes or treating an operand-size prefix as an address size.
    return (ins.imm_offset or ins.size) - ins.disp_offset if ins.disp_offset else 0


def register_family(cs, r):
    name = cs.reg_name(r)
    for root, aliases in (('rax', ('ax', 'al', 'ah')), ('rbx', ('bx', 'bl', 'bh')),
                          ('rcx', ('cx', 'cl', 'ch')), ('rdx', ('dx', 'dl', 'dh')),
                          ('rsi', ('si', 'sil')), ('rdi', ('di', 'dil')),
                          ('rbp', ('bp', 'bpl')), ('rsp', ('sp', 'spl'))):
        if name in aliases:
            return root
    if name.startswith('r') and name[-1:] in ('b', 'w') and name[1:-1].isdigit():
        return name[:-1]
    return reg32(cs, r)


class BodyProof:
    def __init__(self, old, new, mapping):
        self.a, self.b, self.mapping = old, new, dict(mapping)
        counts = Counter(mapping.values())
        self.ambiguous = {a for a, b in mapping.items() if counts[b] != 1}
        self.cs = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
        self.cs.detail = True
        self.cache = {}

    def compare(self, fo, fn):
        key = (fo, fn)
        if key not in self.cache:
            self.cache[key] = self._compare(fo, fn)
        return self.cache[key]

    def _compare(self, fo, fn):
        out = {'identical': False, 'old': hex(fo), 'new': hex(fn), 'masked_bytes': 0, 'relocations': []}

        def fail(why):
            out['reason'] = why
            return out

        if fo in self.ambiguous or self.mapping.get(fo) != fn:
            return fail('missing or ambiguous function mapping')
        ro, rn = self.a.funcs.get(fo), self.b.funcs.get(fn)
        if not ro or not rn:
            return fail('no proven function bounds')
        if [(b-fo, e-fo) for b, e in ro] != [(b-fn, e-fn) for b, e in rn]:
            return fail('function chunk boundaries differ')
        tables = {}
        normalized = bytearray()
        rels = []

        def mapped(x, y):
            # Internal branches and table entries preserve exact byte offsets, even across unwind chunks.
            ox, oy = owner(self.a, x), owner(self.b, y)
            if ox == fo or oy == fn:
                return ox == fo and oy == fn and x-fo == y-fn
            if x in self.mapping:
                return x not in self.ambiguous and self.mapping[x] == y
            return ox is not None and oy is not None and ox not in self.ambiguous and \
                self.mapping.get(ox) == oy and x-ox == y-oy

        for (bo, eo), (bn, en) in zip(ro, rn):
            a, b = bo, bn
            cmp = bound = None
            bases = set()
            while a < eo:
                if a in tables:
                    size = tables[a]
                    if a + size > eo:
                        return fail('switch table crosses a function chunk')
                    a += size
                    b += size
                    continue
                i = next(self.cs.disasm(self.a.img[a:min(a+15, eo)], a, count=1), None)
                j = next(self.cs.disasm(self.b.img[b:min(b+15, en)], b, count=1), None)
                if i is None or j is None or i.size != j.size:
                    return fail(f'+{a-fo:#x}: incomplete decode or instruction size differs')
                if i.mnemonic != j.mnemonic or len(i.operands) != len(j.operands):
                    return fail(f'+{a-fo:#x}: instruction differs')
                mask, new_bases = set(), set()
                if i.mnemonic == 'mov' and len(i.operands) == 2 and all(o.type == X86_OP_REG and o.size == 8
                        for o in i.operands) and i.operands[1].reg in bases:
                    new_bases.add(i.operands[0].reg)
                # A bounded compiler switch: cmp index,N; ja outside; table uses that unchanged index.
                if i.mnemonic == 'cmp' and len(i.operands) == 2 and i.operands[0].type == X86_OP_REG and \
                        i.operands[1].type == X86_OP_IMM and 0 <= i.operands[1].imm < 4096:
                    cmp = (reg32(self.cs, i.operands[0].reg), i.operands[1].imm + 1)
                elif i.mnemonic == 'ja' and cmp and i.operands[0].type == X86_OP_IMM and i.operands[0].imm > a:
                    bound = (*cmp, i.operands[0].imm)
                    cmp = None
                else:
                    cmp = None
                for x, y in zip(i.operands, j.operands):
                    if x.type != y.type:
                        return fail(f'+{a-fo:#x}: operand type differs')
                    if x.type == X86_OP_IMM and (i.mnemonic == 'call' or i.group(capstone.CS_GRP_JUMP)):
                        if not mapped(x.imm, y.imm):
                            return fail(f'+{a-fo:#x}: branch target has no consistent mapping ({x.imm:#x}->{y.imm:#x})')
                        if i.imm_size != j.imm_size or i.imm_offset != j.imm_offset:
                            return fail('branch encoding differs')
                        if i.imm_size == 4:
                            mask.update(range(i.imm_offset, i.imm_offset + 4))
                        elif bytes(i.bytes) != bytes(j.bytes):
                            return fail('short branch changed')
                        rels.append((x.imm, y.imm, 'branch'))
                    elif x.type == X86_OP_MEM:
                        mx, my = x.mem, y.mem
                        if (mx.base, mx.index, mx.scale, mx.segment) != (my.base, my.index, my.scale, my.segment):
                            return fail(f'+{a-fo:#x}: addressing mode differs')
                        if mx.base == X86_REG_RIP:
                            tx, ty = a+i.size+mx.disp, b+j.size+my.disp
                            # RIP displacements are relocations, not arbitrary struct offsets. Targets must stay
                            # in the same mapped section; cross-function consistency is checked by the stage.
                            image_base = i.mnemonic == 'lea' and tx == ty == 0
                            if not image_base and (section(self.a, tx) is None or section(self.a, tx) != section(self.b, ty)):
                                return fail(f'+{a-fo:#x}: RIP target leaves its section')
                            if i.mnemonic in ('call', 'jmp'):
                                imp = getattr(self.a, 'imports', {}).get(tx)
                                if not imp or imp != getattr(self.b, 'imports', {}).get(ty):
                                    return fail('indirect RIP transfer does not name the same import')
                            if displacement_width(i) != 4 or displacement_width(j) != 4 or i.disp_offset != j.disp_offset:
                                return fail('RIP encoding differs')
                            if tx in self.mapping and not mapped(tx, ty):
                                return fail('RIP target disagrees with the known address map')
                            mask.update(range(i.disp_offset, i.disp_offset+4))
                            rels.append((tx, ty, 'rip'))
                            if i.mnemonic == 'lea' and tx == ty == 0 and i.operands[0].type == X86_OP_REG and i.operands[0].size == 8:
                                new_bases.add(i.operands[0].reg)
                        elif mx.index and mx.scale in (1, 4) and (mx.base == 0 or mx.base in bases) and \
                                section(self.a, mx.disp) and section(self.b, my.disp):
                            if not bound or bound[0] != reg32(self.cs, mx.index) or not a < bound[2]:
                                return fail('switch table has no proven unsigned index bound')
                            n = bound[1]
                            size = n * mx.scale
                            if not (0 <= mx.disp <= len(self.a.img)-size and 0 <= my.disp <= len(self.b.img)-size):
                                return fail('switch table outside image')
                            ta, tb = self.a.img[mx.disp:mx.disp+size], self.b.img[my.disp:my.disp+size]
                            if mx.scale == 4:
                                aa, bb = struct.unpack(f'<{n}I', ta), struct.unpack(f'<{n}I', tb)
                                if not all(mapped(tx, ty) for tx, ty in zip(aa, bb)):
                                    return fail('switch table targets differ or have no mapping')
                                rels.extend((tx, ty, 'switch') for tx, ty in zip(aa, bb))
                            elif ta != tb:
                                return fail('switch byte map differs')
                            else:
                                bound = (bound[0], max(ta)+1, bound[2])
                            if owner(self.a, mx.disp) == fo or owner(self.b, my.disp) == fn:
                                if mx.disp-fo != my.disp-fn or mx.disp < a+i.size:
                                    return fail('switch table position overlaps code or changed')
                                tables[mx.disp] = size
                            if i.disp_offset != j.disp_offset or displacement_width(i) != displacement_width(j):
                                return fail('switch table encoding differs')
                            mask.update(range(i.disp_offset, i.disp_offset+displacement_width(i)))
                            rels.append((mx.disp, my.disp, 'table'))
                        elif mx.disp != my.disp:
                            return fail(f'+{a-fo:#x}: non-relocation displacement differs')
                aa, bb = bytearray(i.bytes), bytearray(j.bytes)
                for k in mask:
                    aa[k] = bb[k] = 0
                if aa != bb:
                    return fail(f'+{a-fo:#x}: non-relocation bytes differ')
                normalized += aa
                out['masked_bytes'] += len(mask)
                # Partial-register writes kill image-base provenance too; copying a complete base is explicit.
                writes = {register_family(self.cs, r) for r in i.regs_access()[1]}
                bases = {r for r in bases if register_family(self.cs, r) not in writes} | new_bases
                # Any write of the switch index kills the bound (the table's destination may write it after use).
                if bound and bound[0] in writes:
                    bound = None
                a += i.size
                b += j.size
        out.update(identical=True, reason='all bytes equal except checked relocation fields',
                   digest=hashlib.sha256(normalized).hexdigest(),
                   relocations=[{'old': hex(x), 'new': hex(y), 'kind': k} for x, y, k in rels])
        return out
