#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Port an exact-build engine profile to a new game build, statically (read-only copies of both exes, never run).

  tools/engine/rebase/build.sh                        # ShroudForge's static profile rebase, built for Linux
  .out/engine-rebase/sfrebase OLD.exe NEW.exe OLD.json enshrouded-<side>-<build> REPORT.json NEW.kfc
  python3 -I tools/engine/port.py --profile OLD.json --old OLD.exe --new NEW.exe --rebase REPORT.json \\
      --build <steam build> --out sigdb/engine/<side>/<build>.json --evidence EVIDENCE.json

Two steps, the first ShroudForge's own:

1. ShroudForge's profile rebase (MIT, Copyright (c) 2026 bonsaibauer; modules/game-profile-discovery, the developer tool
   kfc-runtime-profile-rebase-report, built by tools/engine/rebase/) proves what it can: every code and data address
   through reciprocal-unique original procedures, and every private layout whose consumer code is the same in both
   exes. Its report's partial profile carries those values.
2. This tool completes the fields the rebase leaves unresolved, each by one rule, and refuses (exit 2) when a field has
   no rule or its rule does not hold. The rebase refuses any layout whose consumer code changed, and a changed layout
   always changes its consumer (the displacement is part of the code), so these are the fields a game update moves.
   Functions are paired by sigport's matcher (tools/sigport/matcher.py) and instructions by its alignment:
   - consumers: the old instructions the rebase names for the field (failedConsumers); each one's counterpart in the
     paired new function, same instruction shape, gives the new operand; all must be found and all must agree;
   - procedure: a function address the rebase proposes (targetRva) and the matcher pairs body-identical too;
   - service contract (serviceLayout.contracts[i]): read from the new image's own data: the reflected type's metadata
     by qualified name, size and hash, its slot in the type registry table (the old slot's neighbours), the system
     descriptor by the old descriptor's name with the same read and write views, its function (descriptor + 0x10);
   - tuple: a layout no consumer names: the old functions that use every old value of the field's group, then as
     consumers (the game-program table: systems, stride, count; the entry's binding lists and counts);
   - reflection: a field of a reflected type (itemIdMap guidOffset/itemIdOffset): the field's offset in the new exe's
     reflection, named the same, the type's size and hash unchanged;
   - format: the KFC4 resource map header (valueCountOffset): a file-format constant, kept when the KFC format and
     every other field of the header are unchanged;
   - template reader (entityDefinitionUuidOffset): the old entity-to-template readers that load at the baseline's
     validated UUID offset, mapped as consumers; missing or unpaired readers refuse, never silently copy the offset.
   - Scene query (sceneEntryUuidOffset, sceneEntryStateOffset, sceneEntryReadyState): the Scene's ready-entry query,
     found in the old exe by its code (validate.SCENE_QUERY) and showing every Scene field of the old profile; its UUID
     compare and its state test are the consumers. Taken before the rebase's own consumers: its owner scope for these
     fields is every function with the Scene's three header offsets, which on client 27054636 holds an unrelated
     constructor whose copies the alignment pairs one instruction off;
   - Scene owner (clientSceneOwnerOffset, client only): the load into rcx before each call to that query (the client
     passes its Scene); every call must have it;
   - item registry store (contextItemRegistryOffset): `mov [context + offset], rax` right after each call to the
     ItemRegistry service's factory (the one old function holding the hash of keen::ItemRegistryResource) at the old
     offset.
The tuple rule ignores a function's stack slots ([rsp + d], and [rbp + d] under a frame pointer): on client 27054636 a
large function's locals sit at the binding offsets.
Every reflected type the profile names (contracts' qualifiedType, itemIdMap targetType) must keep its size and hash.

The result is the old profile with the new identity (id, image) and the new values; everything else (provenance,
flags, models) stays as the old profile has it, as ShroudForge's own ports do. Writes JSON the way ShroudForge's files
are written (sorted keys, two-space indent, final newline). Python 3 + capstone (sigport's).
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
from exeinfo import DEFAULT_CACHE, Exe, norm_token  # noqa: E402
from matcher import Matcher, align  # noqa: E402
sys.path.insert(0, str(Path(__file__).resolve().parent))
from validate import ITEM_REGISTRY, SCENE_QUERY, compile_pattern, find, fnv1a32, scene_queries  # noqa: E402

# The game-program table's fields, by group (the tuple rule): a function that uses every old value of the group's
# `with` fields is a consumer of each field of the group.
TUPLES = [
    {'fields': ['/serviceLayout/systemsOffset', '/serviceLayout/systemStride', '/serviceLayout/systemCountOffset'],
     'with': ['/serviceLayout/systemCountOffset']},
    {'fields': ['/serviceLayout/systemNormalBindingsOffset', '/serviceLayout/systemNormalCountOffset',
                '/serviceLayout/systemAlternateBindingsOffset', '/serviceLayout/systemAlternateCountOffset'],
     'with': ['/serviceLayout/systemNormalBindingsOffset', '/serviceLayout/systemNormalCountOffset',
              '/serviceLayout/systemAlternateBindingsOffset', '/serviceLayout/systemAlternateCountOffset']},
]
REFLECTION = {'/resourceLayout/itemIdMap/guidOffset': 'objectId', '/resourceLayout/itemIdMap/itemIdOffset': 'itemId'}
FORMAT = {'/resourceLayout/map/valueCountOffset': '/resourceLayout/map/'}
TEMPLATE_UUID = '/ecsReadLayout/entityDefinitionUuidOffset'
# The Scene fields the Scene's ready-entry query shows (validate.SCENE_QUERY), the client's Scene the load before each
# call to it shows, and the world context's ItemRegistry service the store of its factory's result shows.
SCENE_FIELDS = {'/ecsReadLayout/sceneEntryUuidOffset': 'uuid_rva', '/ecsReadLayout/sceneEntryStateOffset': 'state_rva',
                '/ecsReadLayout/sceneEntryReadyState': 'state_rva'}
CLIENT_SCENE_OWNER = '/ecsReadLayout/clientSceneOwnerOffset'
CONTEXT_ITEM_REGISTRY = '/resourceLayout/contextItemRegistryOffset'
CONTRACT_KEYS = ('metadataRva', 'registrySlotRva', 'mutableSystemDescriptorRva', 'mutableSystemFunctionRva')
SAME_SHAPE = 0.85  # sigport's alignment quality of an instruction of the same shape (numbers and registers aside)


class PortError(Exception):
    pass


def pointer_get(doc, path):
    for part in path.strip('/').split('/'):
        doc = doc[int(part)] if isinstance(doc, list) else doc[part.replace('~1', '/').replace('~0', '~')]
    return doc


def pointer_set(doc, path, value):
    parts = path.strip('/').split('/')
    for part in parts[:-1]:
        doc = doc[int(part)] if isinstance(doc, list) else doc[part]
    last = parts[-1]
    if isinstance(doc, list):
        doc[int(last)] = value
    else:
        doc[last] = value


def dumps(profile):
    return json.dumps(profile, indent=2, sort_keys=True, ensure_ascii=False) + '\n'


def pe_identity(path):
    data = Path(path).read_bytes()
    at = struct.unpack_from('<I', data, 0x3c)[0]
    return {'sha256': hashlib.sha256(data).hexdigest(), 'timestamp': struct.unpack_from('<I', data, at + 8)[0],
            'size': struct.unpack_from('<I', data, at + 24 + 56)[0]}


def signed(raw):
    return int.from_bytes(raw, 'little', signed=True) if raw else None


def operands(ins):
    """{'disp': value, 'imm': value} of a decoded instruction; a memory operand without a displacement reads + 0."""
    out = {}
    if ins['disp_off']:
        out['disp'] = signed(ins['b'][ins['disp_off']:ins['disp_off'] + ins['disp_size']])
    elif '[' in ins['o'] and 'rip' not in ins['o']:
        out['disp'] = 0
    if ins['imm_off']:
        out['imm'] = int.from_bytes(ins['b'][ins['imm_off']:ins['imm_off'] + ins['imm_size']], 'little')
    return out


def frame_pointer(insns):
    """Does the function make rbp its frame pointer (lea rbp, [rsp +- d] or mov rbp, rsp in its prologue)?"""
    return any((i['m'] == 'lea' and i['o'].startswith('rbp, [rsp')) or (i['m'] == 'mov' and i['o'] == 'rbp, rsp')
               for i in insns[:32])


def world_operands(ins, frame):
    """operands() without a stack slot's displacement: [rsp + d], and [rbp + d] under a frame pointer, are the function's
    own locals, never an engine object's fields."""
    out = operands(ins)
    base = re.search(r'\[(\w+)', ins['o'])
    if 'disp' in out and base and (base.group(1) == 'rsp' or (frame and base.group(1) == 'rbp')):
        del out['disp']
    return out


def rip_target(ins):
    if not ins['rip'] or not ins['disp_off']:
        return None
    return ins['a'] + ins['s'] + signed(ins['b'][ins['disp_off']:ins['disp_off'] + ins['disp_size']])


class Images:
    """Both exes, sigport's function pairing (old -> new) and instruction alignment."""

    def __init__(self, old, new, cache=DEFAULT_CACHE, log=None):
        self.a = Exe(old, cache, quiet=True)
        self.b = Exe(new, cache, quiet=True)
        matcher = Matcher(self.a, self.b, log=log).run()
        self.m, self.how = dict(matcher.m), dict(matcher.how)
        self._aligned = {}

    def aligned(self, fo, fn):
        key = (fo, fn)
        if key not in self._aligned:
            io, inn = self.a.function_insns(fo), self.b.function_insns(fn)
            self._aligned[key] = (io, inn, align([norm_token(i) for i in io], [norm_token(i) for i in inn]))
        return self._aligned[key]

    def counterpart(self, fo, rva):
        """(old instruction, new instruction or None, quality, new function or None) of the old instruction at rva."""
        fn = self.m.get(fo)
        if fn is None:
            return None, None, 0.0, None
        io, inn, mapping = self.aligned(fo, fn)
        for k, ins in enumerate(io):
            if ins['a'] == rva:
                hit = mapping.get(k)
                return ins, (inn[hit[0]] if hit else None), (hit[1] if hit else 0.0), fn
        return None, None, 0.0, fn

    # ---- image data ----------------------------------------------------------------------------------------------
    @staticmethod
    def q(e, rva):
        return struct.unpack_from('<Q', e.img, rva)[0]

    @staticmethod
    def d(e, rva):
        return struct.unpack_from('<I', e.img, rva)[0]

    def ptr(self, e, rva):
        v = self.q(e, rva)
        return v - e.base if e.base <= v < e.base + len(e.img) else None

    @staticmethod
    def cstr(e, rva):
        return bytes(e.img[rva:rva + 512]).split(b'\0')[0].decode('latin1') if rva is not None else None

    @staticmethod
    def strings(e, s):
        b, out, at = s.encode() + b'\0', [], 0
        while True:
            k = e.img.find(b, at)
            if k < 0:
                return out
            if k == 0 or e.img[k - 1] == 0:
                out.append(k)
            at = k + 1

    @staticmethod
    def slots(e, rva):
        pat, out, at = struct.pack('<Q', e.base + rva), [], 0
        while True:
            k = e.img.find(pat, at)
            if k < 0:
                return out
            if k % 8 == 0:
                out.append(k)
            at = k + 1

    def metadata(self, e, qualified):
        """Reflected type metadata: +0x20 -> qualified name (+0x28 its length), +0x40 size, +0x50 hash."""
        out = []
        for s in self.strings(e, qualified):
            for p in self.slots(e, s):
                m = p - 0x20
                if m >= 0 and self.q(e, m + 0x28) == len(qualified):
                    out.append(m)
        return out

    def type_facts(self, e, qualified):
        found = self.metadata(e, qualified)
        if len(found) != 1:
            raise PortError('%s: reflected type %s found %d times' % (e.path, qualified, len(found)))
        m = found[0]
        return m, self.d(e, m + 0x40), self.d(e, m + 0x50)

    def field_offset(self, e, qualified, name):
        """A reflected type's field offset: fields at +0x58 (count +0x48), 0x30 each: name at +0, offset at +0x18."""
        m = self.type_facts(e, qualified)[0]
        fields, count = self.ptr(e, m + 0x58), self.d(e, m + 0x48)
        hits = [self.d(e, fields + 0x30 * k + 0x18) for k in range(count)
                if self.cstr(e, self.ptr(e, fields + 0x30 * k)) == name]
        if len(hits) != 1:
            raise PortError('%s: field %s of %s found %d times' % (e.path, name, qualified, len(hits)))
        return hits[0]

    def descriptors(self, e, name):
        """System descriptors: +0 -> name (+8 its length), +0x10 -> the system's function in .text."""
        out = []
        for s in self.strings(e, name):
            for p in self.slots(e, s):
                f = self.ptr(e, p + 0x10)
                if self.q(e, p + 8) == len(name) and f is not None and e.section_of(f) == '.text':
                    out.append((p, f))
        return out

    def views(self, e, descriptor):
        """The descriptor's read and write views (+0x98/+0xa0 reads, +0xb0/+0xb8 writes; {name, length} each)."""
        def names(at, n):
            return [self.cstr(e, self.ptr(e, at + 16 * k)) for k in range(n)] if at is not None and n <= 64 else None
        return (names(self.ptr(e, descriptor + 0x98), self.q(e, descriptor + 0xa0)),
                names(self.ptr(e, descriptor + 0xb0), self.q(e, descriptor + 0xb8)))

    def type_name(self, e, metadata):
        return self.cstr(e, self.ptr(e, metadata + 0x20)) if metadata is not None else None


class Porter:
    def __init__(self, profile, images, report):
        self.old = profile
        self.img = images
        self.report = report
        self.new = json.loads(json.dumps(report.get('candidateProfile') or report['partialProfile']))
        self.evidence = []
        # what the rebase proved: a completion rule never overrides it with another value
        self.proved = {f['path']: f['after'] for f in report.get('evidence', {}).get('fields', [])
                       if isinstance(f, dict) and 'path' in f and 'after' in f}

    def put(self, path, value, rule, **facts):
        before = pointer_get(self.old, path)
        if path in self.proved and self.proved[path] != value:
            raise PortError('%s: %s gives %r, the rebase proved %r' % (path, rule, value, self.proved[path]))
        pointer_set(self.new, path, value)
        self.evidence.append(dict({'path': path, 'before': before, 'after': value, 'rule': rule}, **facts))

    # ---- rules ---------------------------------------------------------------------------------------------------
    def consumers(self, path, before, items):
        values, seen = {}, []
        for c in items:
            fo, at = c['sourceProcedureRva'], c['sourceInstructionRva']
            old, new, quality, fn = self.img.counterpart(fo, at)
            if old is None or new is None or quality < SAME_SHAPE:
                raise PortError('%s: consumer 0x%x in 0x%x has no counterpart of the same shape (function %s)' % (
                    path, at, fo, hex(fn) if fn is not None else 'unpaired'))
            kinds = [k for k, v in operands(old).items() if v == before]
            if not kinds:
                raise PortError('%s: consumer 0x%x does not hold %d' % (path, at, before))
            value = operands(new).get(kinds[0])
            values[value] = values.get(value, 0) + 1
            seen.append({'old': '0x%x %s %s' % (old['a'], old['m'], old['o']), 'new': '0x%x %s %s' % (new['a'], new['m'], new['o']),
                         'function': ['0x%x' % fo, '0x%x' % fn], 'paired': list(self.img.how.get(fo, ()))})
        if len(values) != 1 or None in values:
            raise PortError('%s: consumers disagree: %s' % (path, values))
        self.put(path, next(iter(values)), 'consumers', consumers=seen)

    def procedure(self, path, entry):
        source, target = entry['sourceRva'], entry.get('targetRva')
        paired = self.img.m.get(source)
        how = self.img.how.get(source, ('unpaired',))
        if target is None or paired != target or how[0] != 'identical':
            raise PortError('%s: rebase proposes %s, matcher pairs 0x%x with %s (%s)' % (
                path, hex(target) if target is not None else None, source, hex(paired) if paired else None, how[0]))
        self.put(path, target, 'procedure', paired=list(how), rebaseReason=entry.get('reason'))

    def contract(self, index):
        base = '/serviceLayout/contracts/%d/' % index
        c = pointer_get(self.old, base.rstrip('/'))
        a, b = self.img.a, self.img.b
        qualified, key = c['qualifiedType'], c['key']
        old_meta, size, digest = self.img.type_facts(a, qualified)
        if (old_meta, size, digest) != (c['metadataRva'], c['size'], c['qualifiedHash']):
            raise PortError('%s: the old exe does not show the profile\'s %s' % (base, qualified))
        meta, new_size, new_digest = self.img.type_facts(b, qualified)
        if (new_size, new_digest) != (c['size'], c['qualifiedHash']):
            raise PortError('%s: %s changed size or hash (%d %#x)' % (base, qualified, new_size, new_digest))
        # the registry slot: the old slot's place in its table, found by its neighbours' types
        def row(e, slot):
            return [self.img.type_name(e, self.img.ptr(e, slot + 8 * k)) for k in range(-8, 9)]
        old_row = row(a, c['registrySlotRva'])
        if self.img.ptr(a, c['registrySlotRva']) != old_meta:
            raise PortError('%s: the old registry slot does not hold the type' % base)
        scored = sorted(((sum(1 for x, y in zip(old_row, row(b, s)) if x is not None and x == y), s)
                         for s in self.img.slots(b, meta)), reverse=True)
        if not scored or scored[0][0] < 8 or (len(scored) > 1 and scored[1][0] >= scored[0][0]):
            raise PortError('%s: no unique registry table slot for %s: %s' % (base, qualified, scored[:3]))
        slot = scored[0][1]
        # the system descriptor: the old one's name, the same views, the key among its writes
        name = self.img.cstr(a, self.img.ptr(a, c['mutableSystemDescriptorRva']))
        old_views = self.img.views(a, c['mutableSystemDescriptorRva'])
        if key not in (old_views[1] or []) or self.img.ptr(a, c['mutableSystemDescriptorRva'] + 0x10) != c['mutableSystemFunctionRva']:
            raise PortError('%s: the old descriptor is not %s\'s writer' % (base, key))
        found = [(p, f) for p, f in self.img.descriptors(b, name) if self.img.views(b, p) == old_views]
        if len(found) != 1:
            raise PortError('%s: descriptor %s with views %s found %d times' % (base, name, old_views, len(found)))
        descriptor, function = found[0]
        paired = self.img.m.get(c['mutableSystemFunctionRva'])
        facts = {'type': qualified, 'size': new_size, 'hash': '0x%08x' % new_digest, 'system': name, 'reads': old_views[0],
                 'writes': old_views[1], 'slotNeighbours': scored[0][0], 'functionPairedBySigport': hex(paired) if paired else None}
        for k, v in zip(CONTRACT_KEYS, (meta, slot, descriptor, function)):
            self.put(base + k, v, 'service-contract', **facts)

    def tuple_rule(self, group):
        a = self.img.a
        with_values = [pointer_get(self.old, p) for p in group['with']]
        fields = [(p, pointer_get(self.old, p)) for p in group['fields']]
        users = None
        for v in with_values:
            fs = set()
            pat = struct.pack('<I', v & 0xffffffff)
            text = a.img[a.text_lo:a.text_hi]
            at = 0
            while True:
                k = text.find(pat, at)
                if k < 0:
                    break
                f = a.func_of(a.text_lo + k)
                if f is not None:
                    fs.add(f)
                at = k + 1
            uses = set()
            for f in fs:
                insns = a.function_insns(f)
                frame = frame_pointer(insns)
                if any(v in world_operands(i, frame).values() for i in insns):
                    uses.add(f)
            users = uses if users is None else users & uses
        if not users:
            raise PortError('%s: no old function uses %s together' % (group['fields'][0], with_values))
        for path, before in fields:
            items = []
            for f in sorted(users):
                insns = a.function_insns(f)
                frame = frame_pointer(insns)
                for ins in insns:
                    if before in world_operands(ins, frame).values():
                        items.append({'sourceProcedureRva': f, 'sourceInstructionRva': ins['a']})
            self.consumers(path, before, items)
            self.evidence[-1]['rule'] = 'tuple'
            self.evidence[-1]['tupleFunctions'] = ['0x%x' % f for f in sorted(users)]

    def reflection(self, path, field):
        mp = pointer_get(self.old, '/resourceLayout/itemIdMap')
        qualified = mp['targetType']
        if self.img.field_offset(self.img.a, qualified, field) != pointer_get(self.old, path):
            raise PortError('%s: the old exe\'s %s.%s is not the profile\'s' % (path, qualified, field))
        self.put(path, self.img.field_offset(self.img.b, qualified, field), 'reflection', type=qualified, field=field)

    def template_uuid(self, path):
        # As in validate.py's template readers: map lookup -> record -> definition -> 16-byte load. The baseline's
        # runtime evidence identifies which of the definition's fields is its UUID; follow those exact old loads.
        prefix = ('48 8D 8F {map:d32} E8 {find:rel32} 48 3B 87 {count:d32} 73 ?? 48 8B 8F {table:d32} '
                  '48 8D 04 C1 48 85 C0 74 ?? 48 8B 00 48 85 C0 74 ?? 48 8B 40 {definition:d8}')
        end = compile_pattern(prefix)[1][-1][2] + 1
        ecs, a = self.old['ecsReadLayout'], self.img.a
        before, items = pointer_get(self.old, path), []
        for at, fields in find(a.img, 0, prefix):
            if (fields['count'], fields['table'], fields['definition']) != (
                    ecs['entityManagerCount'], ecs['entityManagerTable'], ecs['entityDefinitionPointer']):
                continue
            fo = a.func_of(at)
            if fo is not None:
                for ins in a.function_insns(fo):
                    if (ins['a'] == at + end and ins['m'] == 'movups' and ins['o'].startswith('xmm') and
                            operands(ins) == {'disp': before}):
                        items.append({'sourceProcedureRva': fo, 'sourceInstructionRva': ins['a']})
        if not items:
            raise PortError('%s: no original entity-to-template reader loads the validated UUID offset' % path)
        self.consumers(path, before, items)

    def scene_query(self, path):
        """The old exe's Scene ready-entry query, found by its code; it must show every Scene field of the old profile."""
        a = self.img.a
        hits = [h for h in scene_queries(a.img, 0, a.text_lo, a.text_hi) if 'state' in h[1]]
        if len(hits) != 1:
            raise PortError('%s: the Scene ready-entry query found %d times in the old exe' % (path, len(hits)))
        at, q = hits[0]
        ecs, w = self.old['ecsReadLayout'], self.old['ecsWriteLayout']
        want = {'lock': w['sceneLockOffset'], 'entries': ecs['sceneEntriesPointerOffset'], 'count': ecs['sceneEntriesCountOffset'],
                'stride': ecs['sceneEntryStride'], 'uuid': ecs['sceneEntryUuidOffset'], 'state': ecs['sceneEntryStateOffset'],
                'ready': ecs['sceneEntryReadyState']}
        if any(q[k] != v for k, v in want.items()) or q['uuid_hi'] != q['uuid'] + 8:
            raise PortError('%s: the old exe\'s Scene query shows %s, the profile %s' % (
                path, {k: q[k] for k in want}, want))
        return at, q

    def scene_field(self, path):
        at, q = self.scene_query(path)
        fo = self.img.a.func_of(at)
        self.consumers(path, pointer_get(self.old, path), [{'sourceProcedureRva': fo, 'sourceInstructionRva': q[SCENE_FIELDS[path]]}])
        self.evidence[-1]['rule'] = 'scene-query'
        self.evidence[-1]['sceneQuery'] = '0x%x' % at

    def client_scene_owner(self, path):
        """The client's Scene: the load into rcx (the last write of rcx) before each call to the Scene query."""
        if self.old.get('target') != 'enshrouded.exe':
            raise PortError('%s: only a client reads its Scene through the client object' % path)
        at, _ = self.scene_query(path)
        a, before, items = self.img.a, pointer_get(self.old, path), []
        for caller in sorted(set(a.callers.get(at, ()))):
            insns = a.function_insns(caller)
            for k, ins in enumerate(insns):
                if ins['m'] != 'call' or ins['o'] != hex(at):
                    continue
                load = None
                for prior in reversed(insns[max(0, k - 8):k]):
                    if prior['branch'] or prior['m'] in ('call', 'ret', 'jmp'):
                        break
                    if prior['o'].split(',')[0] in ('rcx', 'ecx', 'cx', 'cl', 'ch'):
                        load = prior
                        break
                if (load is None or load['m'] != 'mov' or not re.fullmatch(r'rcx, qword ptr \[r\w+ \+ 0x[0-9a-f]+\]', load['o']) or
                        operands(load) != {'disp': before}):
                    raise PortError('%s: the call at 0x%x is not given the client\'s Scene at + %d (%s)' % (
                        path, ins['a'], before, load and '%s %s' % (load['m'], load['o'])))
                items.append({'sourceProcedureRva': caller, 'sourceInstructionRva': load['a']})
        if not items:
            raise PortError('%s: no call to the Scene query at 0x%x in the old exe' % (path, at))
        self.consumers(path, before, items)
        self.evidence[-1]['rule'] = 'scene-owner'

    def context_item_registry(self, path):
        """The world context's ItemRegistry service: the store of what the service's factory (the one old function holding
        the hash of keen::ItemRegistryResource) returns, `mov qword ptr [context + offset], rax` right after the call."""
        a, h = self.img.a, fnv1a32(ITEM_REGISTRY)
        for e in (a, self.img.b):
            if self.img.type_facts(e, ITEM_REGISTRY)[2] != h:
                raise PortError('%s: %s does not carry its hash in %s' % (path, ITEM_REGISTRY, getattr(e, 'path', e)))
        if self.img.type_facts(a, ITEM_REGISTRY)[1] != self.img.type_facts(self.img.b, ITEM_REGISTRY)[1]:
            raise PortError('%s: %s changed size' % (path, ITEM_REGISTRY))
        factories, at, text = set(), 0, a.img[a.text_lo:a.text_hi]
        while True:
            k = text.find(struct.pack('<I', h), at)
            if k < 0:
                break
            f = a.func_of(a.text_lo + k)
            if f is not None and any(h == operands(i).get('imm') for i in a.function_insns(f)):
                factories.add(f)
            at = k + 1
        if len(factories) != 1:
            raise PortError('%s: %d old functions hold the hash of %s' % (path, len(factories), ITEM_REGISTRY))
        factory, before, items = next(iter(factories)), pointer_get(self.old, path), []
        for caller in sorted(set(a.callers.get(factory, ()))):
            insns = a.function_insns(caller)
            for k, ins in enumerate(insns[:-1]):
                store = insns[k + 1]
                if (ins['m'] == 'call' and ins['o'] == hex(factory) and store['m'] == 'mov' and
                        re.fullmatch(r'qword ptr \[r\w+ \+ 0x[0-9a-f]+\], rax', store['o']) and operands(store) == {'disp': before}):
                    items.append({'sourceProcedureRva': caller, 'sourceInstructionRva': store['a']})
        if not items:
            raise PortError('%s: no old caller of the %s factory 0x%x stores its service at + %d' % (path, ITEM_REGISTRY, factory, before))
        self.consumers(path, before, items)
        self.evidence[-1]['rule'] = 'item-registry-store'
        self.evidence[-1]['factory'] = '0x%x' % factory

    def run(self, unresolved):
        # every reflected type the profile names keeps its size and hash
        mp = self.old.get('resourceLayout', {}).get('itemIdMap')
        if mp:
            for e in (self.img.a, self.img.b):
                _, size, digest = self.img.type_facts(e, mp['targetType'])
                if (size, digest) != (mp['targetSize'], mp['targetHash']):
                    raise PortError('itemIdMap: %s is %d bytes, hash %#x in %s' % (mp['targetType'], size, digest, e.path))
        contracts = set()
        tuples = {}
        for group in TUPLES:
            for p in group['fields']:
                tuples[p] = group
        done_tuples = []
        for entry in unresolved:
            path = entry.get('path')
            if path is None:
                continue  # a reflected type whose layout changed: the profile's own types are checked above
            before = pointer_get(self.old, path)
            if path.startswith('/serviceLayout/contracts/') and path.rsplit('/', 1)[1] in CONTRACT_KEYS:
                contracts.add(int(path.split('/')[3]))
            elif path in tuples:
                if tuples[path] not in done_tuples:
                    done_tuples.append(tuples[path])
            elif path in SCENE_FIELDS:
                self.scene_field(path)
            elif path == CLIENT_SCENE_OWNER:
                self.client_scene_owner(path)
            elif path == CONTEXT_ITEM_REGISTRY:
                self.context_item_registry(path)
            elif entry.get('failedConsumers'):
                self.consumers(path, before, entry['failedConsumers'])
            elif path.endswith('Rva') and 'sourceRva' in entry:
                self.procedure(path, entry)
            elif path in REFLECTION:
                self.reflection(path, REFLECTION[path])
            elif path in FORMAT:
                prefix = FORMAT[path]
                others = [e for e in unresolved if (e.get('path') or '').startswith(prefix) and e['path'] != path]
                if others or self.report['target']['kfcFormat'] != self.old['kfcFormat']:
                    raise PortError('%s: the header is not otherwise unchanged in the same KFC format' % path)
                self.put(path, before, 'format', kfcFormat=self.old['kfcFormat'])
            elif path == TEMPLATE_UUID:
                self.template_uuid(path)
            else:
                raise PortError('%s: unresolved by the rebase (%s) and no rule completes it' % (path, entry.get('reason')))
        for index in sorted(contracts):
            self.contract(index)
        for group in done_tuples:
            self.tuple_rule(group)
        return self.new


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--profile', required=True, type=Path, help='the old build\'s profile (sigdb/engine/<side>/<build>.json)')
    ap.add_argument('--old', required=True, help='read-only copy of the old build\'s exe')
    ap.add_argument('--new', required=True, help='read-only copy of the new build\'s exe')
    ap.add_argument('--rebase', required=True, type=Path, help='ShroudForge\'s rebase report (tools/engine/rebase/)')
    ap.add_argument('--build', required=True, help='the new Steam build id')
    ap.add_argument('--out', type=Path, help='write the profile here (default: stdout)')
    ap.add_argument('--evidence', type=Path, help='write the completion evidence here')
    ap.add_argument('--cache', default=str(DEFAULT_CACHE))
    a = ap.parse_args()
    old = json.loads(a.profile.read_text())
    report = json.loads(a.rebase.read_text())
    for name in (a.old, a.new):
        if Path(name).is_symlink() or not Path(name).is_file():
            print('%s: not a regular file (copies only, never a link into a game install)' % name, file=sys.stderr)
            return 2
    src, dst = pe_identity(a.old), pe_identity(a.new)
    if src != old['image'] or report['source']['sha256'] != src['sha256'] or report['target']['sha256'] != dst['sha256']:
        print('the profile, the rebase report and the exes are not the same builds', file=sys.stderr)
        return 2
    if Path(a.new).name != old['target'] or report['target']['target'] != old['target']:
        print('target %s: not %s' % (Path(a.new).name, old['target']), file=sys.stderr)
        return 2
    try:
        porter = Porter(old, Images(a.old, a.new, a.cache), report)
        new = porter.run(report['evidence'].get('unresolved', []) if not report.get('complete') else [])
    except PortError as error:
        print('port incomplete: %s' % error, file=sys.stderr)
        return 2
    side = 'client' if old['target'] == 'enshrouded.exe' else 'server'
    new['id'] = 'enshrouded-%s-%s' % (side, a.build)
    new['image'] = dst
    text = dumps(new)
    if a.out:
        a.out.parent.mkdir(parents=True, exist_ok=True)
        a.out.write_text(text, encoding='utf-8', newline='\n')
    else:
        sys.stdout.write(text)
    if a.evidence:
        rebased = [f for f in report['evidence'].get('fields', []) if f.get('before') != f.get('after')]
        a.evidence.write_text(json.dumps({
            'profile': new['id'], 'source': old['id'], 'old': src, 'new': dst,
            'rebase': {'complete': report.get('complete'), 'resolved': len(report['evidence'].get('fields', [])),
                       'changedByRebase': [{'path': f['path'], 'before': f['before'], 'after': f['after'],
                                            'role': f.get('role')} for f in rebased]},
            'completed': porter.evidence}, indent=2, sort_keys=True) + '\n')
    changed = sorted({e['path'] for e in porter.evidence if e['before'] != e['after']})
    print('ported %s -> %s: %d fields completed (%d changed): %s' % (old['id'], new['id'], len(porter.evidence),
                                                                     len(changed), ', '.join(changed)), file=sys.stderr)
    return 0


if __name__ == '__main__':
    sys.exit(main())
