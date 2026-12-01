#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Static check of a ported engine profile against a read-only COPY of its executable (never the installed game, never
run). Reads the file only; prints one line per check and exits non-zero on any failure.

  python3 -I tools/engine/validate.py sigdb/engine/server/26430253.json /path/to/copy/enshrouded_server.exe

ecsReadLayout: every field that code in the exe pins down is read out of that code and compared (ecs_read_checks):
the entity manager inside the world (GetComponent, GetEntityTransform), the entity map's count, slots, occupancy bits
and keys and its id hash (GetEntityTransform, GetComponentByType and the map lookup it calls), the record's layout,
chunk and row and the layout's bits, offsets and strides (GetComponentByType), the record's id, chunk and row again
(the change tracker the profile names), the record's definition pointer and the definition's UUID offset (the
engine's own entity-to-template reader), the world inside the GameServer (two GameServer functions). Each function is
found by its own code, never by an address. The fields no code shows by itself are listed with what confirms them at
run time (RUNTIME_ONLY). The Scene's fields (its lock, the entry list, its stride, the entry's UUID, state and ready
state) come out of the Scene's ready-entry query, the client's Scene out of the load before each call to it, and
resourceLayout.contextItemRegistryOffset out of the world contexts' stores of the ItemRegistry service (scene_checks,
since client 27054636).

serviceLayout and the fields a game update moves with the world's program table (service_checks, since server
27054986): the named-service records and the system binding lists and counts (the binding writer), the program table,
stride and count (the program runner and loop), ecsWriteLayout.executionModeOffset (the world constructor),
buildingPropSpawnLayout.sourceEntityIdsOffset (ShroudForge's source helper and the spawn owner) and the change tracker's
context. The named-service contract against the image's data (contract_checks): the reflected type's metadata, its
registry slot, the mutable system's descriptor and function, as ShroudForge resolves them at run time.
"""
import bisect
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

# ecsReadLayout fields no function of the exe shows by itself, and what confirms them when Kiln runs.
RUNTIME_ONLY = {
    'entityGeneration': 'no function reads it alone; a recycled id validates stale only through it (in-game check, '
                        'and the profile\'s own runtime evidence)',
    'executionRegistryOwnerOffset': 'every view checks the entity manager\'s owner word against the execution owner '
                                    'plus this offset (ecs-manager-registry-owner-mismatch otherwise)',
    'clientSceneOwnerOffset': 'the dedicated server never reads it (a client shows it: the Scene the client passes to the '
                              'Scene query); every client view resolves the Scene list through it, twice',
    'sceneEntriesCapacityOffset': 'the view reads the active Scene list (count <= capacity <= the bound) twice',
    'sceneEntryContextOffset': 'the ready entry\'s context must be nonzero and the same on the second read',
    'entityDefinitionUuidOffset': 'the code shows the engine copies the definition whole at this offset; which of its '
                                  '16-byte fields is the template UUID the in-game check shows (it logs the UUID)',
    'maximumEntities': 'a bound Kiln applies to the entity map\'s capacity, not a fact of the code',
    'maximumSceneEntries': 'a bound Kiln applies to the Scene list, not a fact of the code',
}
ENTITY_HASH = 0x045d9f3b  # the multiplier of the entity map's id hash, the one Kiln's probe uses (ecs_engine.cpp)
HOLE = re.compile(r'\{([a-z_0-9]+):(d8|d32|rel32)\}')
WIDTH = {'d8': 1, 'd32': 4, 'rel32': 4}


def compile_pattern(pattern):
    """'48 8D BA {map:d32} ?? E8 {find:rel32}' -> (regex, [(name, kind, offset)])."""
    rx, holes, n = b'', [], 0
    for tok in re.findall(r'\{[^}]+\}|\?\?|[0-9A-Fa-f]{2}', pattern):
        m = HOLE.fullmatch(tok)
        if m:
            holes.append((m.group(1), m.group(2), n))
            rx += b'.' * WIDTH[m.group(2)]
            n += WIDTH[m.group(2)]
        elif tok == '??':
            rx += b'.'
            n += 1
        else:
            rx += re.escape(bytes([int(tok, 16)]))
            n += 1
    return re.compile(rx, re.S), holes


def find(text, text_va, pattern, lo=None, hi=None):
    """Every match of `pattern` in .text (RVAs lo..hi): [(rva, {hole: value})]; rel32 holes give the target RVA."""
    rx, holes = compile_pattern(pattern)
    start = 0 if lo is None else max(0, lo - text_va)
    end = len(text) if hi is None else min(len(text), hi - text_va)
    out, at = [], start
    while True:
        m = rx.search(text, at, end)
        if not m:
            return out
        values = {}
        for name, kind, off in holes:
            raw = text[m.start() + off: m.start() + off + WIDTH[kind]]
            if kind == 'rel32':
                values[name] = text_va + m.start() + off + 4 + struct.unpack('<i', raw)[0]
            else:
                values[name] = raw[0] if kind == 'd8' else struct.unpack('<I', raw)[0]
        out.append((text_va + m.start(), values))
        at = m.start() + 1


# The Scene's ready-entry query (is the Scene's entry with this UUID ready): it takes the Scene's lock, walks the entry
# list (pointer, count, stride), compares each entry's 16-byte UUID and tests the entry's state against the ready state,
# the fields ShroudForge's ready-Scene read uses. The match starts at the function's first byte; the je's target is the
# state test, `cmp byte ptr [entry + state], ready` (scene_queries).
SCENE_QUERY = ('48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 48 8D 99 {lock:d32} 48 8B F9 48 8B CB 48 8B F2 E8 ?? ?? ?? ?? '
               '84 C0 75 ?? E8 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 84 C0 74 ?? 0F 10 06 4C 8B 8F {count:d32} 45 33 C0 '
               '0F 29 44 24 20 4D 85 C9 74 ?? 48 8B 97 {entries:d32} 4C 8B 54 24 28 4C 8B 5C 24 20 49 8B CB 49 8B C2 '
               '48 33 4A {uuid:d8} 48 33 42 {uuid_hi:d8} 48 0B C8 74 {ready_at:d8} 49 FF C0 48 81 C2 {stride:d32} 4D 3B C1 72 ??')
# The reflected resource type of the ItemRegistry service a world context creates and keeps (its factory is the one
# function holding the type's hash; the world context stores the service it returns at contextItemRegistryOffset).
ITEM_REGISTRY = 'keen::ItemRegistryResource'
# The client's active-context constructor: its result is kept in mainActiveContextOffset. A client also creates the
# dedicated-server context (another caller of the ItemRegistry factory); that context's layout does not prove this one.
CLIENT_CONTEXT = 'E8 {context:rel32} 48 8B 8F {other:d32} 48 89 87 {active:d32}'


def fnv1a32(text):
    h = 0x811c9dc5
    for b in text.encode():
        h = ((h ^ b) * 0x01000193) & 0xffffffff
    return h


def scene_queries(text, text_va, lo=None, hi=None):
    """Every Scene ready-entry query in .text: [(rva of its first byte, values)]; values add the UUID compare's RVA
    (uuid_rva) and, when the je lands on it, the state test's state, ready state and RVA (state, ready, state_rva)."""
    _, holes = compile_pattern(SCENE_QUERY)
    at = {name: off for name, _, off in holes}
    out = []
    for rva, values in find(text, text_va, SCENE_QUERY, lo, hi):
        values = dict(values, uuid_rva=rva + at['uuid'] - 3)
        test = rva + at['ready_at'] + 1 + values['ready_at']
        raw = bytes(text[test - text_va:test - text_va + 4])
        if raw[:2] == b'\x80\x7a' and len(raw) == 4:
            values.update(state=raw[2], ready=raw[3], state_rva=test)
        out.append((rva, values))
    return out


def calls_to(text, text_va, target):
    """RVAs of every `call rel32` in .text whose target is `target`."""
    out, at = [], 0
    while True:
        k = text.find(b'\xe8', at)
        if k < 0 or k + 5 > len(text):
            return out
        if text_va + k + 5 + struct.unpack_from('<i', text, k + 1)[0] == target:
            out.append(text_va + k)
        at = k + 1


def rcx_loads_before(text, text_va, call, window=24):
    """The displacement of the nearest `mov rcx, qword ptr [r64 + d32]` that ends at most `window` bytes before a call
    (None without one): the object the call is given. Decode the suffix to prove the argument reaches the call without
    a register clobber or a control-flow boundary; a nearby load alone is not proof."""
    import capstone
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md.detail = True
    k = call - text_va
    for j in range(k - 7, max(k - window - 1, -1), -1):
        b = text[j:j + 3]
        if b[0] in (0x48, 0x49) and b[1] == 0x8B and 0x88 <= b[2] <= 0x8F and b[2] != 0x8C:
            suffix = list(md.disasm(bytes(text[j:k]), text_va + j))
            if not suffix or suffix[-1].address + suffix[-1].size != call:
                return None
            for ins in suffix[1:]:
                if (any(ins.group(g) for g in (capstone.CS_GRP_JUMP, capstone.CS_GRP_CALL, capstone.CS_GRP_RET,
                                              capstone.CS_GRP_IRET, capstone.CS_GRP_INT)) or
                        any(ins.reg_name(r) in ('rcx', 'ecx', 'cx', 'cl', 'ch') for r in ins.regs_access()[1])):
                    return None
            return struct.unpack_from('<I', text, j + 3)[0]
    return None


def rax_stores_after(text, text_va, call):
    """The displacement of `mov qword ptr [r64 + d32], rax` directly after a call (None otherwise): where the caller
    keeps what the call returned."""
    k = call - text_va + 5
    b = text[k:k + 3]
    if len(b) == 3 and b[0] in (0x48, 0x49) and b[1] == 0x89 and 0x80 <= b[2] <= 0x87 and b[2] != 0x84:
        return struct.unpack_from('<I', text, k + 3)[0]
    return None


def scene_checks(profile, text, text_va, starts):
    """The Scene fields (sceneLockOffset, the entry list, its stride, the entry's UUID, state and ready state) out of the
    Scene's ready-entry query; on the client the Scene it is given, the client's clientSceneOwnerOffset (the load before
    each call to it); resourceLayout.contextItemRegistryOffset out of the world contexts' stores of the ItemRegistry
    service their factory returns (the one function holding the hash of keen::ItemRegistryResource; starts: the .pdata
    function starts). Returns (checks, shown) as service_checks."""
    checks, shown = [], set()
    ecs, w, res = profile['ecsReadLayout'], profile['ecsWriteLayout'], profile['resourceLayout']

    def same(section, model, field, value, where):
        ok = model[field] == value
        checks.append((ok, '%s.%s %d = %s (%s)' % (section, field, model[field], where, value)))
        if ok:
            shown.add('%s.%s' % (section, field))

    queries = [q for q in scene_queries(text, text_va) if 'state' in q[1]]
    checks.append((len(queries) == 1, 'the Scene\'s ready-entry query found once by its code (%d match%s)' % (
        len(queries), '' if len(queries) == 1 else 'es')))
    if len(queries) == 1:
        at, q = queries[0]
        same('ecsWriteLayout', w, 'sceneLockOffset', q['lock'], 'the query\'s Scene lock')
        same('ecsReadLayout', ecs, 'sceneEntriesPointerOffset', q['entries'], 'the query\'s entry list')
        same('ecsReadLayout', ecs, 'sceneEntriesCountOffset', q['count'], 'the query\'s entry count')
        same('ecsReadLayout', ecs, 'sceneEntryStride', q['stride'], 'the query\'s entry stride')
        checks.append((q['uuid_hi'] == q['uuid'] + 8, 'the query compares a 16-byte UUID (entry + %d, + %d)' % (q['uuid'], q['uuid_hi'])))
        same('ecsReadLayout', ecs, 'sceneEntryUuidOffset', q['uuid'], 'the query\'s UUID compare')
        same('ecsReadLayout', ecs, 'sceneEntryStateOffset', q['state'], 'the query\'s state test')
        same('ecsReadLayout', ecs, 'sceneEntryReadyState', q['ready'], 'the query\'s ready state')
        if profile['target'] == 'enshrouded.exe':
            given = [rcx_loads_before(text, text_va, call) for call in calls_to(text, text_va, at)]
            owners = sorted({d for d in given if d is not None})
            ok = len(owners) == 1 and None not in given
            checks.append((ok, 'every call to the query is given the client\'s Scene (client + %s)' % owners))
            if ok:
                same('ecsReadLayout', ecs, 'clientSceneOwnerOffset', owners[0], 'the Scene the client passes to the query')
    begins, h = sorted(starts), fnv1a32(ITEM_REGISTRY)
    factories, at = set(), 0
    while True:
        k = text.find(struct.pack('<I', h), at)
        if k < 0:
            break
        i = bisect.bisect_right(begins, text_va + k) - 1
        if i >= 0:
            factories.add(begins[i])
        at = k + 1
    checks.append((len(factories) == 1, 'the %s factory found once by its type hash 0x%08x (%d)' % (ITEM_REGISTRY, h, len(factories))))
    if len(factories) == 1:
        calls = calls_to(text, text_va, next(iter(factories)))
        if profile['target'] == 'enshrouded.exe':
            contexts = {v['context'] for _, v in find(text, text_va, CLIENT_CONTEXT)
                        if v['active'] == res['mainActiveContextOffset'] and v['context'] in starts}
            checks.append((len(contexts) == 1, "the client's active-context constructor found once by its result's store (%d)" % len(contexts)))
            # The .pdata start owning the service creation must be that constructor, not a different context's.
            calls = [c for c in calls if bisect.bisect_right(begins, c) > 0 and
                     begins[bisect.bisect_right(begins, c) - 1] in contexts] if len(contexts) == 1 else []
        stores = sorted({d for d in (rax_stores_after(text, text_va, c) for c in calls) if d is not None})
        ok = stores == [res['contextItemRegistryOffset']]
        checks.append((ok, 'resourceLayout.contextItemRegistryOffset %d = a world context\'s store of the service the factory '
                       'returns (context + %s)' % (res['contextItemRegistryOffset'], stores)))
        if ok:
            shown.add('resourceLayout.contextItemRegistryOffset')
    return checks, shown


def ecs_read_checks(ecs, write, text, text_va):
    """The profile's ecsReadLayout (and the change tracker of its ecsWriteLayout) against the code of .text.
    Returns (checks, shown): checks = [(ok, text)], shown = the ecsReadLayout fields the code showed."""
    checks, shown = [], set()

    def ok(cond, line, *fields):
        checks.append((bool(cond), line))
        if cond:
            shown.update(fields)

    def one(name, pattern, lo=None, hi=None):
        hits = find(text, text_va, pattern, lo, hi)
        checks.append((len(hits) == 1, '%s found once by its code (%d match%s)' % (name, len(hits), '' if len(hits) == 1 else 'es')))
        return hits[0] if len(hits) == 1 else None

    # The entity manager inside the world, and its registry owner word at +0 (GetComponent: registry = *storage).
    gc = one('GetComponent', '48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8D BA {storage:d32} 44 89')
    if gc:
        ok(gc[1]['storage'] == ecs['executionEntityManagerOffset'],
           'executionEntityManagerOffset %d = GetComponent\'s world + %d' % (ecs['executionEntityManagerOffset'], gc[1]['storage']),
           'executionEntityManagerOffset')
        reg = find(text, text_va, '48 8B 0F 41 8B D9 48 81 C1 {components:d32} E8', gc[0], gc[0] + 96)
        ok(len(reg) == 1 and ecs['entityManagerOwnerOffset'] == 0,
           'entityManagerOwnerOffset %d: GetComponent reads the registry owner at the entity manager + 0' % ecs['entityManagerOwnerOffset'],
           'entityManagerOwnerOffset')
    get = one('GetEntityTransform', '48 89 5C 24 08 57 48 83 EC 20 48 8D B9 {storage:d32} 89 54 24 38 48 8D 8F')
    get_map = None
    if get:
        ok(get[1]['storage'] == ecs['executionEntityManagerOffset'],
           'executionEntityManagerOffset %d = GetEntityTransform\'s world + %d' % (ecs['executionEntityManagerOffset'], get[1]['storage']),
           'executionEntityManagerOffset')
        maps = find(text, text_va, '48 8D 8F {map:d32} 48 8D 54 24 38 E8 {find:rel32} 48 3B 87 {count:d32} 73 ?? 48 8B 97 {table:d32}',
                    get[0], get[0] + 96)
        ok(len(maps) == 1, 'GetEntityTransform looks the entity up in the entity map')
        if len(maps) == 1:
            get_map = maps[0][1]
            ok(get_map['count'] == ecs['entityManagerCount'],
               'entityManagerCount %d = GetEntityTransform\'s bound check (manager + %d)' % (ecs['entityManagerCount'], get_map['count']),
               'entityManagerCount')
            ok(get_map['table'] == ecs['entityManagerTable'],
               'entityManagerTable %d = GetEntityTransform\'s record slots (manager + %d)' % (ecs['entityManagerTable'], get_map['table']),
               'entityManagerTable')
    # The component address calculation (GetComponentByType) and the map lookup it calls.
    by_type = one('GetComponentByType',
                  '48 89 5C 24 08 48 89 74 24 10 44 89 4C 24 20 57 48 83 EC 20 48 8D BA {map:d32} 48 8B D9 48 8B CF '
                  '48 8D 54 24 48 49 8B F0 E8 {find:rel32} 48 3B 47 {cap:d8} 0F 83 ?? ?? ?? ?? 48 8B 57 {values:d8} '
                  '4C 8D 04 C2 4D 85 C0 0F 84 ?? ?? ?? ?? 4D 8B 00 4D 85 C0 74 ?? 48 85 F6 74 ?? 44 0F B7 0E '
                  '4D 8B 50 {layout:d8} 41 8B C1 48 C1 E8 06 41 0F B6 C9 49 8B 14 C2')
    if by_type:
        v = by_type[1]
        ok(v['map'] + v['cap'] == ecs['entityManagerCount'],
           'entityManagerCount %d = GetComponentByType\'s map %d + capacity %d' % (ecs['entityManagerCount'], v['map'], v['cap']),
           'entityManagerCount')
        ok(v['map'] + v['values'] == ecs['entityManagerTable'],
           'entityManagerTable %d = GetComponentByType\'s map %d + slots %d' % (ecs['entityManagerTable'], v['map'], v['values']),
           'entityManagerTable')
        ok(not get_map or (get_map['map'] == v['map'] and get_map['find'] == v['find']),
           'GetEntityTransform and GetComponentByType use the same entity map and lookup')
        ok(v['layout'] == ecs['entityLayout'], 'entityLayout %d = GetComponentByType\'s record + %d' % (ecs['entityLayout'], v['layout']),
           'entityLayout')
        ok(ecs['componentBits'] == 0,
           'componentBits %d: GetComponentByType tests the bit in the layout\'s words at + 0 ([layout + index / 64 * 8])' % ecs['componentBits'],
           'componentBits')
        fields = find(text, text_va, '43 0F B7 94 4A {strides:d32} 41 8B 40 {row:d8} 43 0F B7 8C 4A {offsets:d32} '
                      '48 0F AF C2 48 03 C8 48 8B C3 49 03 48 {storage:d8}', by_type[0], by_type[0] + 256)
        ok(len(fields) == 1, 'GetComponentByType computes the component address (offset + row * stride + chunk)')
        if len(fields) == 1:
            f = fields[0][1]
            ok(f['strides'] == ecs['componentStrides'], 'componentStrides %d = GetComponentByType\'s layout + %d' % (ecs['componentStrides'], f['strides']), 'componentStrides')
            ok(f['offsets'] == ecs['componentOffsets'], 'componentOffsets %d = GetComponentByType\'s layout + %d' % (ecs['componentOffsets'], f['offsets']), 'componentOffsets')
            ok(f['row'] == ecs['entityRow'], 'entityRow %d = GetComponentByType\'s record + %d' % (ecs['entityRow'], f['row']), 'entityRow')
            ok(f['storage'] == ecs['entityStorage'], 'entityStorage %d = GetComponentByType\'s record + %d' % (ecs['entityStorage'], f['storage']), 'entityStorage')
        look = find(text, text_va, '48 89 5C 24 08 48 89 7C 24 10 83 79 {count32:d8} 00 4C 8B C9 4C 8B 59 {cap:d8} 74 ?? 8B 1A 8B C3 '
                    '49 8B 79 {bits:d8} C1 E8 10 33 C3 69 D0 {k1:d32} 8B C2 C1 E8 10 33 C2 69 C0 {k2:d32}', v['find'], v['find'] + 64)
        ok(len(look) == 1 and look[0][0] == v['find'], 'the entity map lookup GetComponentByType calls (RVA 0x%x) hashes the id' % v['find'])
        if len(look) == 1:
            m = look[0][1]
            ok(m['cap'] == v['cap'], 'the lookup bounds the probe by the same capacity (map + %d)' % m['cap'])
            ok(v['map'] + m['bits'] == ecs['entityManagerOccupancy'],
               'entityManagerOccupancy %d = map %d + the lookup\'s occupancy bits %d' % (ecs['entityManagerOccupancy'], v['map'], m['bits']),
               'entityManagerOccupancy')
            ok(m['k1'] == ENTITY_HASH and m['k2'] == ENTITY_HASH,
               'the lookup\'s id hash multiplies by 0x%08x twice, as Kiln\'s probe does' % ENTITY_HASH)
            keys = find(text, text_va, '4D 8B 51 {keys:d8} 41 39 1C 82', v['find'], v['find'] + 0x70)
            ok(len(keys) == 1 and v['map'] + keys[0][1]['keys'] == ecs['entityManagerKeys'],
               'entityManagerKeys %d = map %d + the lookup\'s 32-bit keys %s' % (
                   ecs['entityManagerKeys'], v['map'], keys[0][1]['keys'] if len(keys) == 1 else '?'), 'entityManagerKeys')
    # The change tracker the profile names: the entity record's chunk and row, and its id passed on.
    tracker = write.get('changeTrackerRva')
    if tracker is not None:
        head = find(text, text_va, '4D 8B 50 {storage:d8} 49 8B F0 41 0F B7 E9 4C 8B F2 45 8B 48 {row:d8}', tracker, tracker + 0x40)
        ident = find(text, text_va, '44 8B 46 {id:d8}', tracker, tracker + 0x140)
        ok(len(head) == 1 and head[0][1]['storage'] == ecs['entityStorage'] and head[0][1]['row'] == ecs['entityRow'],
           'entityStorage %d and entityRow %d = the change tracker\'s record reads' % (ecs['entityStorage'], ecs['entityRow']),
           'entityStorage', 'entityRow')
        ok(len(ident) == 1 and ident[0][1]['id'] == ecs['entityId'],
           'entityId %d = the change tracker passes the record\'s id (record + %s)' % (ecs['entityId'], ident[0][1]['id'] if len(ident) == 1 else '?'),
           'entityId')
    # The engine's own entity-to-template reader: map lookup, the record's definition, 16 bytes of UUID.
    reader = ('48 8D 8F {map:d32} E8 {find:rel32} 48 3B 87 {count:d32} 73 ?? 48 8B 8F {table:d32} '
              '48 8D 04 C1 48 85 C0 74 ?? 48 8B 00 48 85 C0 74 ?? 48 8B 40 {definition:d8} 0F 10 {modrm:d8}')
    defs = find(text, text_va, reader)
    modrm_at = [off for name, _, off in compile_pattern(reader)[1] if name == 'modrm'][0]
    ok(len(defs) >= 1, 'the engine\'s entity-to-template reader found by its code (%d)' % len(defs))
    if defs:
        uuid = ecs.get('entityDefinitionUuidOffset')
        agree = all(d['count'] == ecs['entityManagerCount'] and d['table'] == ecs['entityManagerTable'] and
                    d['definition'] == ecs['entityDefinitionPointer'] and (not by_type or d['find'] == by_type[1]['find'])
                    for _, d in defs)
        ok(agree, 'entityDefinitionPointer %d = the template reader\'s record + %s (map, count, slots and lookup as above)' % (
            ecs['entityDefinitionPointer'], sorted({d['definition'] for _, d in defs})), 'entityDefinitionPointer')
        # movups xmm0, [rax] (modrm 0x00) copies at + 0; [rax + d8] (0x40) at + d8. The definition holds more than one
        # 16-byte field, so this shows the profile's offset is one the engine copies whole, not which one is the UUID.
        offsets = set()
        for rva, d in defs:
            if d['modrm'] == 0x00:
                offsets.add(0)
            elif d['modrm'] == 0x40:
                offsets.add(text[rva + modrm_at + 1 - text_va])
        ok(uuid in offsets,
           'entityDefinitionUuidOffset %s: the engine copies 16 bytes of the definition at + %s (one of them)' % (uuid, sorted(offsets)))
    # The world inside the GameServer: two of its functions read or set it.
    worlds = [find(text, text_va, '48 89 87 {world:d32} 48 89 4C 24 30 4C 8D 87'),
              find(text, text_va, '49 8B 8E {world:d32} E8 ?? ?? ?? ?? 49 8B CE E8 ?? ?? ?? ?? 44 38 BD ?? ?? ?? ?? 74 ?? '
                   '49 8B CE E8')]
    ok(all(len(w) == 1 and w[0][1]['world'] == ecs['mainExecutionOwnerOffset'] for w in worlds),
       'mainExecutionOwnerOffset %d = the world the GameServer stores and reads (%s)' % (
           ecs['mainExecutionOwnerOffset'], [w[0][1]['world'] if len(w) == 1 else '?' for w in worlds]), 'mainExecutionOwnerOffset')
    return checks, shown


def service_checks(profile, text, text_va):
    """The fields a game update moves with the world's program table and the building query context, each read out of
    code found by its own bytes: the named-service binding writer (the records ShroudForge's named services read and
    the system's binding lists and counts it fills, resolve_named_service.cpp resolve), the program runner and the
    program loop (the table, its stride and count), the world constructor's execution-mode store, ShroudForge's
    building-prop source helper (submit_building_prop_spawn.cpp source_recipe) and the spawn owner that reads the same
    list and the change tracker's context. Returns (checks, shown): shown = '<section>.<field>' names the code showed."""
    checks, shown = [], set()
    s, w = profile['serviceLayout'], profile['ecsWriteLayout']
    spawn = profile['buildingPropSpawnLayout']

    def one(name, pattern, lo=None, hi=None):
        hits = find(text, text_va, pattern, lo, hi)
        checks.append((len(hits) == 1, '%s found once by its code (%d match%s)' % (name, len(hits), '' if len(hits) == 1 else 'es')))
        return hits[0] if len(hits) == 1 else None

    def same(section, model, field, value, where):
        ok = model[field] == value
        checks.append((ok, '%s.%s %d = %s (%d)' % (section, field, model[field], where, value)))
        if ok:
            shown.add('%s.%s' % (section, field))

    writer = one('the named-service binding writer',
                 '41 0F B6 92 {ncount:d32} 80 FA 80 74 ?? 0F B7 01 4C 69 C0 {rstride:d32} 4C 03 85 {records:d32} '
                 '49 8B 80 {normal:d32} 49 89 84 D2 {nbind:d32} 41 FE 82 {ncount2:d32} 41 F6 80 ?? ?? ?? ?? ?? '
                 '41 0F B6 82 {acount:d32}')
    if writer:
        h = writer[1]
        checks.append((h['ncount'] == h['ncount2'], 'the binding writer counts the normal bindings it appends (%d, %d)' % (h['ncount'], h['ncount2'])))
        same('serviceLayout', s, 'systemNormalCountOffset', h['ncount'], 'the binding writer\'s normal count')
        same('serviceLayout', s, 'systemNormalBindingsOffset', h['nbind'], 'the binding writer\'s normal list')
        same('serviceLayout', s, 'systemAlternateCountOffset', h['acount'], 'the binding writer\'s alternate count')
        same('serviceLayout', s, 'recordStride', h['rstride'], 'the binding writer\'s record stride')
        same('serviceLayout', s, 'recordsPointerOffset', h['records'], 'the binding writer\'s records')
        same('serviceLayout', s, 'recordNormalPointerOffset', h['normal'], 'the binding writer\'s record normal pointer')
        alt = one('the binding writer\'s alternate half', '48 8B C8 49 8B 80 {alt:d32} 49 89 84 CA {abind:d32}', writer[0], writer[0] + 0x100)
        if alt:
            same('serviceLayout', s, 'recordAlternatePointerOffset', alt[1]['alt'], 'the binding writer\'s record alternate pointer')
            same('serviceLayout', s, 'systemAlternateBindingsOffset', alt[1]['abind'], 'the binding writer\'s alternate list')
    runner = one('the program runner', '41 0F B7 04 24 41 0F B6 4E 08 48 69 E8 {stride:d32} 48 81 C5 {systems:d32} 49 03 ED')
    if runner:
        same('serviceLayout', s, 'systemStride', runner[1]['stride'], 'the program runner\'s stride')
        same('serviceLayout', s, 'systemsOffset', runner[1]['systems'], 'the program runner\'s table')
    loop = one('the program loop', '0F B7 87 {count:d32} 48 FF C6 49 81 C6 {stride:d32} 48 3B F0 72')
    if loop:
        same('serviceLayout', s, 'systemCountOffset', loop[1]['count'], 'the program loop\'s count')
        same('serviceLayout', s, 'systemStride', loop[1]['stride'], 'the program loop\'s stride')
    mode = one('the execution mode store', '41 0F B6 06 88 87 {mode:d32} 49 8B 46 38 48 89 87')
    if mode:
        same('ecsWriteLayout', w, 'executionModeOffset', mode[1]['mode'], 'the world constructor\'s execution mode')
    helper = one('the source helper', '8B 41 08 4C 8B C2 85 C0 75 ?? 89 02 48 8B C2 C3 8D 50 FF 48 8B 01 48 03 D2 48 8B 88 '
                 '{source:d32} 8B 04 D1 41 89 00 49 8B C0 C3')
    if helper:
        same('buildingPropSpawnLayout', spawn, 'sourceEntityIdsOffset', helper[1]['source'], 'the source helper\'s list')
    owner = one('the spawn owner', '45 33 D2 4C 89 10 84 D2 74 ?? 49 8B 09 48 8B 91 {source:d32} 48 89 50 08 41 0F B7 48 0A '
                '66 89 48 10 44 88 78 12 49 8B 09 48 8B 11 48 81 C2 {tracker:d32}')
    if owner:
        same('buildingPropSpawnLayout', spawn, 'sourceEntityIdsOffset', owner[1]['source'], 'the spawn owner\'s list')
        same('ecsWriteLayout', w, 'changeTrackerContextOffset', owner[1]['tracker'], 'the spawn owner\'s change tracker context')
    return checks, shown


def contract_checks(profile, read, base, starts):
    """Each named-service contract against the image's own data (read(rva, n) -> bytes or None): the reflected type's
    metadata (+0x20 its qualified name, +0x40 size, +0x50 hash), the registry slot holding it, the mutable system's
    descriptor (+0x10 its function, a .pdata start; +0x98/+0xa0 reads, +0xb0/+0xb8 writes, the key among the writes),
    as ShroudForge's resolve checks them at run time (resolve_named_service.cpp)."""
    checks = []

    def q(rva):
        raw = read(rva, 8)
        return struct.unpack('<Q', raw)[0] if raw else None

    def u32(rva):
        raw = read(rva, 4)
        return struct.unpack('<I', raw)[0] if raw else None

    def text(va, n=256):
        """The NUL-terminated string at an image pointer, at most n bytes with its NUL; None otherwise."""
        if va is None or va < base:
            return None
        out = b''
        for k in range(n):
            ch = read(va - base + k, 1)
            if ch is None:
                return None
            if ch == b'\0':
                return out.decode('latin1')
            out += ch
        return None

    for c in profile.get('serviceLayout', {}).get('contracts', []):
        meta, slot = c['metadataRva'], c['registrySlotRva']
        desc, fn = c['mutableSystemDescriptorRva'], c['mutableSystemFunctionRva']
        name = text(q(meta + 0x20), len(c['qualifiedType']) + 1)
        checks.append((name == c['qualifiedType'] and q(meta + 0x28) == len(c['qualifiedType']) and
                       u32(meta + 0x40) == c['size'] and u32(meta + 0x50) == c['qualifiedHash'],
                       'metadataRva 0x%x is %s\'s reflected type: %s, %s bytes, hash %s' % (
                           meta, c['qualifiedType'], name, u32(meta + 0x40), u32(meta + 0x50))))
        checks.append((q(slot) == base + meta, 'registrySlotRva 0x%x holds the type\'s metadata' % slot))
        views = []
        for at, count in ((0x98, 0xa0), (0xb0, 0xb8)):
            pointer, n = q(desc + at), q(desc + count)
            if pointer is None or n is None or n > 64 or pointer < base:
                views.append(None)
                continue
            views.append([text(q(pointer - base + 16 * k)) for k in range(n)])
        checks.append((views[1] is not None and views[0] is not None and len(views[0]) + len(views[1]) <= 64 and
                       views[1].count(c['key']) == 1 and c['key'] not in views[0],
                       'mutableSystemDescriptorRva 0x%x is a system that writes %s (reads %s, writes %s)' % (
                           desc, c['key'], views[0], views[1])))
        checks.append((q(desc + 0x10) == base + fn and fn in starts,
                       'mutableSystemFunctionRva 0x%x is the descriptor\'s function and a .pdata function start' % fn))
    return checks


def pe(data):
    pe_at = struct.unpack_from('<I', data, 0x3c)[0]
    if data[:2] != b'MZ' or data[pe_at:pe_at + 4] != b'PE\0\0':
        raise SystemExit('not a PE image')
    machine, count, timestamp = struct.unpack_from('<HHI', data, pe_at + 4)
    optional_size = struct.unpack_from('<H', data, pe_at + 20)[0]
    optional = pe_at + 24
    if struct.unpack_from('<H', data, optional)[0] != 0x20b or machine != 0x8664:
        raise SystemExit('not an AMD64 PE32+ image')
    base = struct.unpack_from('<Q', data, optional + 24)[0]
    size_of_image = struct.unpack_from('<I', data, optional + 56)[0]
    sections = {}
    for i in range(count):
        s = optional + optional_size + 40 * i
        name = data[s:s + 8].rstrip(b'\0').decode()
        vsize, va, rsize, raw = struct.unpack_from('<IIII', data, s + 8)
        characteristics = struct.unpack_from('<I', data, s + 36)[0]
        sections[name] = (va, max(vsize, rsize), raw, rsize, characteristics)
    return timestamp, size_of_image, base, sections


def main():
    profile_path, binary_path = Path(sys.argv[1]), Path(sys.argv[2])
    if binary_path.is_symlink() or not binary_path.is_file():
        raise SystemExit('%s: not a regular file (copies only, never a link into a game install)' % binary_path)
    profile = json.loads(profile_path.read_text())
    data = binary_path.read_bytes()
    timestamp, size_of_image, base, sections = pe(data)
    failures = 0

    def ok(cond, text):
        nonlocal failures
        print(('ok   ' if cond else 'FAIL ') + text)
        failures += not cond

    def section_of(rva):
        for name, (va, size, raw, rsize, ch) in sections.items():
            if va <= rva < va + size:
                return name
        return None

    def file_bytes(rva, n):
        for name, (va, size, raw, rsize, ch) in sections.items():
            if va <= rva and rva + n <= va + min(size, rsize):
                return data[raw + rva - va: raw + rva - va + n]
        return None
    pdata = sections.get('.pdata')
    starts = set()
    if pdata:
        va, size, raw, rsize, ch = pdata
        for off in range(raw, raw + min(size, rsize), 12):
            b, e, u = struct.unpack_from('<III', data, off)
            if b:
                starts.add(b)
    image = profile['image']
    ok(hashlib.sha256(data).hexdigest() == image['sha256'], 'sha256 of the file = image.sha256')
    ok(timestamp == image['timestamp'], 'PE TimeDateStamp %d = image.timestamp' % timestamp)
    ok(size_of_image == image['size'], 'PE SizeOfImage %d = image.size (file length %d)' % (size_of_image, len(data)))
    ok(binary_path.name == profile['target'], 'file name = target %s' % profile['target'])
    w = profile['ecsWriteLayout']
    ok(file_bytes(w['changeTrackerRva'], 33) == bytes.fromhex(w['changeTrackerBytes']),
       'changeTrackerRva 0x%x holds changeTrackerBytes' % w['changeTrackerRva'])
    code = [('ecsWriteLayout.threadCallbackRva', w['threadCallbackRva']),
            ('ecsWriteLayout.changeTrackerRva', w['changeTrackerRva']),
            ('resourceWriteLayout.threadCallbackRva', profile['resourceWriteLayout']['threadCallbackRva']),
            ('resourceLayout.resourceServiceIdCallbackRva', profile['resourceLayout']['resourceServiceIdCallbackRva']),
            ('resourceLayout.resourceServiceHandleCallbackRva', profile['resourceLayout']['resourceServiceHandleCallbackRva'])]
    sd = profile.get('systemDependencyLayout', {})
    for key in ('recordBuilderRva', 'accessSetPackRva', 'compatibilityPredicateRva'):
        if key in sd:
            code.append(('systemDependencyLayout.' + key, sd[key]))
    for name, rva in code:
        ok(rva in starts and section_of(rva) == '.text', '%s 0x%x is a .pdata function start in .text' % (name, rva))
    for key in ('threadRegistryLockRva', 'threadRegistryEntriesRva', 'threadRegistryCountRva'):
        ok(section_of(w[key]) == '.data', 'ecsWriteLayout.%s 0x%x lies in .data' % (key, w[key]))
    ok(w['threadRegistryEntriesRva'] + w['threadRegistryCapacity'] * w['threadRegistryEntryStride'] <=
       sections['.data'][0] + sections['.data'][1], 'thread registry rows fit in .data')
    owners = profile['ownerLayout']
    text_va, text_size = sections['.text'][0], sections['.text'][1]
    for key in ('rootVtableRva', 'clientVtableRva', 'controllerVtableRva'):
        rva = owners[key]
        if not rva:
            ok(profile['target'] == 'enshrouded_server.exe' and key == 'rootVtableRva', 'ownerLayout.%s 0 (dedicated server)' % key)
            continue
        first = file_bytes(rva, 8)
        target = struct.unpack('<Q', first)[0] - base if first else -1
        ok(section_of(rva) == '.rdata' and text_va <= target < text_va + text_size,
           'ownerLayout.%s 0x%x is a vtable in .rdata whose first slot points into .text' % (key, rva))
    if owners['rootObjectRva']:
        ok(section_of(owners['rootObjectRva']) == '.data', 'ownerLayout.rootObjectRva 0x%x lies in .data' % owners['rootObjectRva'])
    for name in (w['threadName'], profile['resourceWriteLayout']['threadName']):
        ok(name.encode() + b'\0' in data, 'thread name "%s" is a string in the image' % name)
    ecs = profile.get('ecsReadLayout')
    if ecs:
        text_va, _, text_raw, text_rsize, _ = sections['.text']
        text = data[text_raw:text_raw + text_rsize]
        checks, shown = ecs_read_checks(ecs, w, text, text_va)
        scene, scene_shown = scene_checks(profile, text, text_va, starts)
        for cond, line in checks + scene:
            ok(cond, line)
        shown |= {name.split('.', 1)[1] for name in scene_shown if name.startswith('ecsReadLayout.')}
        rest = sorted(set(ecs) - shown)
        ok(all(k in RUNTIME_ONLY for k in rest), 'every ecsReadLayout field is shown by code or listed as run-time only '
           '(%d of %d by code)' % (len(shown & set(ecs)), len(ecs)))
        for key in rest:
            print('note ecsReadLayout.%s = %s: %s' % (key, ecs[key], RUNTIME_ONLY.get(key, 'NOT COVERED')))
    if 'serviceLayout' in profile and 'buildingPropSpawnLayout' in profile:
        text_va, _, text_raw, text_rsize, _ = sections['.text']
        checks, _ = service_checks(profile, data[text_raw:text_raw + text_rsize], text_va)
        for cond, line in checks + contract_checks(profile, file_bytes, base, starts):
            ok(cond, line)
    print('%s: %d failure(s)' % (profile_path.name, failures))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
