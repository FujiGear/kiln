#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""validate.py's ecsReadLayout checks over a synthetic .text that holds the engine functions they read (built from a
profile's own values), and what each one does when a field or a function is wrong. With KILN_ENGINE_BINARIES set to a
folder holding read-only copies (server-26430253/enshrouded_server.exe, client-26430625/enshrouded.exe) the real
copies are checked too; never a game install.

  python3 -I tools/engine/test_validate.py
"""
import copy
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import validate as v  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
# every ported profile by '<side>/<build>'; PROFILES['server'] / ['client']: each side's oldest
ALL = {'%s/%s' % (p.parent.name, p.stem): json.loads(p.read_text()) for p in sorted((ROOT / 'sigdb/engine').glob('*/*.json'))}
PROFILES = {side: next(v for k, v in ALL.items() if k.startswith(side + '/')) for side in ('server', 'client')}
TEXT_VA = 0x1000
PAD = b'\xcc' * 64


def d32(x):
    return struct.pack('<I', x)


def hexb(s):
    return bytes.fromhex(s.replace('??', '00'))


class Text:
    """A .text with the functions validate.py looks for, laid out from `ecs` (map at 0x148, as the engine has it)."""

    def __init__(self, ecs, tracker_rva=None, hash_k=v.ENTITY_HASH, uuid_offsets=(0, 0x10), skip=(), twice=()):
        self.blob = bytearray(PAD)
        self.at = {}
        m = 0x148
        storage = ecs['executionEntityManagerOffset']
        find_rva = TEXT_VA + 0x8000  # the lookup goes at a fixed place, after everything else

        def rel(here):
            return struct.pack('<i', find_rva - (TEXT_VA + here + 4))

        def put(name, parts):
            for _ in range(2 if name in twice else 1):
                if name in skip:
                    return
                self.at[name] = TEXT_VA + len(self.blob)
                start = len(self.blob)
                for p in parts:
                    self.blob += p(start) if callable(p) else p
                self.blob += PAD

        def call_then(prefix, suffix):
            # prefix bytes, then E8 rel32 to the lookup, then suffix
            def build(start):
                pos = len(self.blob)
                return prefix + b'\xe8' + rel(pos + len(prefix) + 1) + suffix
            return build

        put('GetComponent', [hexb('48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8D BA') + d32(storage) + hexb('44 89 C3 90') +
                             hexb('48 8B 0F 41 8B D9 48 81 C1') + d32(0x88) + hexb('E8 00 00 00 00')])
        put('GetEntityTransform', [hexb('48 89 5C 24 08 57 48 83 EC 20 48 8D B9') + d32(storage) + hexb('89 54 24 38'),
                                   call_then(hexb('48 8D 8F') + d32(m) + hexb('48 8D 54 24 38'),
                                             hexb('48 3B 87') + d32(ecs['entityManagerCount']) + hexb('73 10 48 8B 97') +
                                             d32(ecs['entityManagerTable']))])
        put('GetComponentByType', [call_then(hexb('48 89 5C 24 08 48 89 74 24 10 44 89 4C 24 20 57 48 83 EC 20 48 8D BA') + d32(m) +
                                             hexb('48 8B D9 48 8B CF 48 8D 54 24 48 49 8B F0'),
                                             hexb('48 3B 47') + bytes([ecs['entityManagerCount'] - m]) + hexb('0F 83 94 00 00 00 48 8B 57') +
                                             bytes([ecs['entityManagerTable'] - m]) +
                                             hexb('4C 8D 04 C2 4D 85 C0 0F 84 83 00 00 00 4D 8B 00 4D 85 C0 74 7B 48 85 F6 74 76 44 0F B7 0E 4D 8B 50') +
                                             bytes([ecs['entityLayout']]) + hexb('41 8B C1 48 C1 E8 06 41 0F B6 C9 49 8B 14 C2 48 D3 EA') +
                                             hexb('43 0F B7 94 4A') + d32(ecs['componentStrides']) + hexb('41 8B 40') + bytes([ecs['entityRow']]) +
                                             hexb('43 0F B7 8C 4A') + d32(ecs['componentOffsets']) + hexb('48 0F AF C2 48 03 C8 48 8B C3 49 03 48') +
                                             bytes([ecs['entityStorage']]))])
        for i, off in enumerate(uuid_offsets):
            tail = hexb('0F 10 00') if off == 0 else hexb('0F 10 40') + bytes([off])
            put('TemplateReader%d' % i, [call_then(hexb('48 8D 8F') + d32(m),
                                                   hexb('48 3B 87') + d32(ecs['entityManagerCount']) + hexb('73 31 48 8B 8F') +
                                                   d32(ecs['entityManagerTable']) + hexb('48 8D 04 C1 48 85 C0 74 21 48 8B 00 48 85 C0 74 19 48 8B 40') +
                                                   bytes([ecs['entityDefinitionPointer']]) + tail)])
        put('GameServerWorldStore', [hexb('48 89 87') + d32(ecs['mainExecutionOwnerOffset']) + hexb('48 89 4C 24 30 4C 8D 87')])
        put('GameServerWorldRead', [hexb('49 8B 8E') + d32(ecs['mainExecutionOwnerOffset']) +
                                    hexb('E8 00 00 00 00 49 8B CE E8 00 00 00 00 44 38 BD 00 00 00 00 74 00 49 8B CE E8')])
        self.tracker = TEXT_VA + len(self.blob) if tracker_rva is None else tracker_rva
        put('ChangeTracker', [hexb('48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 30 4D 8B 50') +
                              bytes([ecs['entityStorage']]) + hexb('49 8B F0 41 0F B7 E9 4C 8B F2 45 8B 48') + bytes([ecs['entityRow']]) +
                              b'\x90' * 32 + hexb('44 8B 46') + bytes([ecs['entityId']]) + hexb('66 89 44 24 20 E8 00 00 00 00')])
        # the lookup
        self.blob += b'\xcc' * (find_rva - TEXT_VA - len(self.blob))
        self.blob += (hexb('48 89 5C 24 08 48 89 7C 24 10 83 79 54 00 4C 8B C9 4C 8B 59') + bytes([ecs['entityManagerCount'] - m]) +
                      hexb('74 75 8B 1A 8B C3 49 8B 79') + bytes([ecs['entityManagerOccupancy'] - m]) +
                      hexb('C1 E8 10 33 C3 69 D0') + d32(hash_k) + hexb('8B C2 C1 E8 10 33 C2 69 C0') + d32(hash_k) +
                      hexb('8B C8 48 C1 E8 10 48 33 C1 49 8D 4B FF 48 23 C1 48 8B D0 0F B6 C8 48 C1 EA 06 4C 8B 04 D7 49 D3 E8 41 F6 C0 01 74 2E 4D 8B 51') +
                      bytes([ecs['entityManagerKeys'] - m]) + hexb('41 39 1C 82 74 27') + PAD)


def run(ecs, text, write=None):
    w = {'changeTrackerRva': text.tracker} if write is None else write
    return v.ecs_read_checks(ecs, w, bytes(text.blob), TEXT_VA)


def failures(checks):
    return [line for ok, line in checks if not ok]


class EcsReadChecks(unittest.TestCase):
    def test_the_ported_profiles_pass_on_their_own_code(self):
        for side, p in ALL.items():
            ecs = p['ecsReadLayout']
            checks, shown = run(ecs, Text(ecs))
            self.assertEqual(failures(checks), [], side)
            # the Scene's fields come out of scene_checks (SceneChecks below)
            shown |= {f.split('.', 1)[1] for f in scene_run(p, SceneText(p))[1] if f.startswith('ecsReadLayout.')}
            self.assertEqual(set(ecs) - shown - set(v.RUNTIME_ONLY), set(), side + ': every field shown or listed')
            for field in ('executionEntityManagerOffset', 'entityManagerOwnerOffset', 'entityManagerCount', 'entityManagerTable',
                          'entityManagerOccupancy', 'entityManagerKeys', 'entityId', 'entityLayout', 'entityStorage', 'entityRow',
                          'componentBits', 'componentOffsets', 'componentStrides', 'entityDefinitionPointer',
                          'mainExecutionOwnerOffset'):
                self.assertIn(field, shown, side)

    def test_a_wrong_field_fails_the_check_that_names_it(self):
        ecs = PROFILES['server']['ecsReadLayout']
        text = Text(ecs)  # the code as it is
        for field in ('executionEntityManagerOffset', 'entityManagerCount', 'entityManagerTable', 'entityManagerOccupancy',
                      'entityManagerKeys', 'entityId', 'entityLayout', 'entityStorage', 'entityRow', 'componentOffsets',
                      'componentStrides', 'entityDefinitionPointer', 'mainExecutionOwnerOffset', 'componentBits',
                      'entityManagerOwnerOffset', 'entityDefinitionUuidOffset'):
            wrong = copy.deepcopy(ecs)
            wrong[field] = ecs[field] + 8
            failed = failures(run(wrong, text)[0])
            self.assertTrue(any(field in line for line in failed), '%s: %s' % (field, failed))

    def test_a_function_missing_or_found_twice_fails(self):
        ecs = PROFILES['client']['ecsReadLayout']
        for skip in ('GetComponent', 'GetEntityTransform', 'GetComponentByType'):
            failed = failures(run(ecs, Text(ecs, skip=(skip,)))[0])
            self.assertTrue(any(skip in line and 'found once' in line for line in failed), skip)
        failed = failures(run(ecs, Text(ecs, twice=('GetComponent',)))[0])
        self.assertTrue(any('GetComponent found once' in line and '2 matches' in line for line in failed), failed)
        failed = failures(run(ecs, Text(ecs, skip=('TemplateReader0', 'TemplateReader1')))[0])
        self.assertTrue(any('template reader' in line for line in failed), failed)

    def test_the_lookup_hash_is_kilns(self):
        ecs = PROFILES['server']['ecsReadLayout']
        failed = failures(run(ecs, Text(ecs, hash_k=0x01000193))[0])
        self.assertTrue(any('id hash' in line for line in failed), failed)

    def test_the_uuid_offset_must_be_one_the_engine_copies(self):
        ecs = copy.deepcopy(PROFILES['server']['ecsReadLayout'])
        ecs['entityDefinitionUuidOffset'] = 0x10
        self.assertEqual(failures(run(ecs, Text(PROFILES['server']['ecsReadLayout']))[0]), [])
        ecs['entityDefinitionUuidOffset'] = 0x20
        self.assertTrue(failures(run(ecs, Text(PROFILES['server']['ecsReadLayout']))[0]))

    def test_the_tracker_is_looked_at_where_the_profile_says(self):
        ecs = PROFILES['server']['ecsReadLayout']
        text = Text(ecs)
        failed = failures(run(ecs, text, {'changeTrackerRva': text.tracker + 0x200})[0])
        self.assertTrue(any('entityId' in line for line in failed), failed)


class ServiceText:
    """A .text with the code validate.py's service_checks reads, laid out from a profile's values: the named-service
    binding writer and its alternate half, the program runner and the program loop, the world constructor's
    execution-mode store, ShroudForge's building-prop source helper and the spawn owner that reads the same list."""

    def __init__(self, profile, skip=(), twice=(), values=None):
        s, w = profile['serviceLayout'], profile['ecsWriteLayout']
        val = dict(nbind=s['systemNormalBindingsOffset'], ncount=s['systemNormalCountOffset'],
                   abind=s['systemAlternateBindingsOffset'], acount=s['systemAlternateCountOffset'],
                   stride=s['systemStride'], systems=s['systemsOffset'], count=s['systemCountOffset'],
                   rstride=s['recordStride'], records=s['recordsPointerOffset'], normal=s['recordNormalPointerOffset'],
                   alt=s['recordAlternatePointerOffset'], mode=w['executionModeOffset'],
                   source=profile['buildingPropSpawnLayout']['sourceEntityIdsOffset'], tracker=w['changeTrackerContextOffset'])
        val.update(values or {})
        self.blob = bytearray(PAD)
        parts = {
            'binding writer': hexb('41 0F B6 92') + d32(val['ncount']) + hexb('80 FA 80 74 7C 0F B7 01 4C 69 C0') + d32(val['rstride']) +
                              hexb('4C 03 85') + d32(val['records']) + hexb('49 8B 80') + d32(val['normal']) + hexb('49 89 84 D2') +
                              d32(val['nbind']) + hexb('41 FE 82') + d32(val['ncount']) + hexb('41 F6 80 B8 00 00 00 04 41 0F B6 82') +
                              d32(val['acount']) + hexb('74 28 3C 80 74 3F 33 C9') + b'\x90' * 32 + hexb('48 8B C8 49 8B 80') +
                              d32(val['alt']) + hexb('49 89 84 CA') + d32(val['abind']),
            'program runner': hexb('41 0F B7 04 24 41 0F B6 4E 08 48 69 E8') + d32(val['stride']) + hexb('48 81 C5') +
                              d32(val['systems']) + hexb('49 03 ED'),
            'program loop': hexb('0F B7 87') + d32(val['count']) + hexb('48 FF C6 49 81 C6') + d32(val['stride']) + hexb('48 3B F0 72 B2'),
            'execution mode store': hexb('41 0F B6 06 88 87') + d32(val['mode']) + hexb('49 8B 46 38 48 89 87 50 7E E1 00'),
            'source helper': hexb('8B 41 08 4C 8B C2 85 C0 75 06 89 02 48 8B C2 C3 8D 50 FF 48 8B 01 48 03 D2 48 8B 88') +
                             d32(val['source']) + hexb('8B 04 D1 41 89 00 49 8B C0 C3'),
            'spawn owner': hexb('45 33 D2 4C 89 10 84 D2 74 2A 49 8B 09 48 8B 91') + d32(val['source']) +
                           hexb('48 89 50 08 41 0F B7 48 0A 66 89 48 10 44 88 78 12 49 8B 09 48 8B 11 48 81 C2') + d32(val['tracker']),
        }
        for name, code in parts.items():
            for _ in range(2 if name in twice else 0 if name in skip else 1):
                self.blob += code + PAD


def service_run(profile, text):
    return v.service_checks(profile, bytes(text.blob), TEXT_VA)


class ServiceChecks(unittest.TestCase):
    FIELDS = {('serviceLayout', 'systemNormalBindingsOffset'): 'nbind', ('serviceLayout', 'systemNormalCountOffset'): 'ncount',
              ('serviceLayout', 'systemAlternateBindingsOffset'): 'abind', ('serviceLayout', 'systemAlternateCountOffset'): 'acount',
              ('serviceLayout', 'systemStride'): 'stride', ('serviceLayout', 'systemsOffset'): 'systems',
              ('serviceLayout', 'systemCountOffset'): 'count', ('serviceLayout', 'recordStride'): 'rstride',
              ('serviceLayout', 'recordsPointerOffset'): 'records', ('serviceLayout', 'recordNormalPointerOffset'): 'normal',
              ('serviceLayout', 'recordAlternatePointerOffset'): 'alt', ('ecsWriteLayout', 'executionModeOffset'): 'mode',
              ('buildingPropSpawnLayout', 'sourceEntityIdsOffset'): 'source', ('ecsWriteLayout', 'changeTrackerContextOffset'): 'tracker'}

    def test_the_ported_profiles_pass_on_their_own_code(self):
        for key, p in ALL.items():
            checks, shown = service_run(p, ServiceText(p))
            self.assertEqual(failures(checks), [], key)
            self.assertEqual(shown, set('%s.%s' % f for f in self.FIELDS), key)

    def test_a_wrong_field_fails_the_check_that_names_it(self):
        for key, p in ALL.items():
            text = ServiceText(p)
            for (section, field) in self.FIELDS:
                wrong = copy.deepcopy(p)
                wrong[section][field] += 8
                failed = failures(service_run(wrong, text)[0])
                self.assertTrue(any(field in line for line in failed), '%s %s: %s' % (key, field, failed))

    def test_a_function_missing_or_found_twice_fails(self):
        p = PROFILES['server']
        for name in ('binding writer', 'program runner', 'program loop', 'execution mode store', 'source helper', 'spawn owner'):
            for kind in ('skip', 'twice'):
                failed = failures(service_run(p, ServiceText(p, **{kind: (name,)}))[0])
                self.assertTrue(any(name in line and 'found once' in line for line in failed), '%s %s: %s' % (name, kind, failed))

    def test_the_code_disagreeing_with_itself_fails(self):
        p = PROFILES['server']
        failed = failures(service_run(p, ServiceText(p, values={'stride': p['serviceLayout']['systemStride'] + 8}))[0])
        self.assertTrue(any('systemStride' in line for line in failed), failed)


def render(pattern, values, fill=0x90):
    """validate.py's pattern language rendered to bytes: holes from values, '??' as fill."""
    import re
    out = b''
    for tok in re.findall(r'\{[^}]+\}|\?\?|[0-9A-Fa-f]{2}', pattern):
        if tok.startswith('{'):
            name, kind = tok[1:-1].split(':')
            out += values[name].to_bytes(1 if kind == 'd8' else 4, 'little')
        else:
            out += bytes([fill if tok == '??' else int(tok, 16)])
    return out


class SceneText:
    """A .text with what scene_checks reads, from a profile's values: the Scene's ready-entry query, a client's call to it
    given the client's Scene, the ItemRegistry service factory (a .pdata start holding the type's hash) and a world
    context's call to it that keeps the service."""

    def __init__(self, profile, skip=(), twice=(), values=None, owner_load=True):
        ecs, w = profile['ecsReadLayout'], profile['ecsWriteLayout']
        val = dict(lock=w['sceneLockOffset'], entries=ecs['sceneEntriesPointerOffset'], count=ecs['sceneEntriesCountOffset'],
                   stride=ecs['sceneEntryStride'], uuid=ecs['sceneEntryUuidOffset'], state=ecs['sceneEntryStateOffset'],
                   ready=ecs['sceneEntryReadyState'], owner=ecs['clientSceneOwnerOffset'],
                   registry=profile['resourceLayout']['contextItemRegistryOffset'])
        val.update(values or {})
        self.blob, self.starts, self.query = bytearray(PAD), set(), []
        _, holes = v.compile_pattern(v.SCENE_QUERY)
        at = {name: off for name, _, off in holes}
        for _ in range(2 if 'query' in twice else 0 if 'query' in skip else 1):
            q = dict(val, uuid_hi=val['uuid'] + 8, ready_at=0)
            body = render(v.SCENE_QUERY, q)
            q['ready_at'] = len(body) + 1 - (at['ready_at'] + 1)
            self.query.append(TEXT_VA + len(self.blob))
            self.starts.add(self.query[-1])
            self.blob += render(v.SCENE_QUERY, q) + b'\x00' + bytes([0x80, 0x7a, val['state'], val['ready']]) + hexb('0F 94 C0 C3') + PAD
        if self.query and profile['target'] == 'enshrouded.exe':
            load = hexb('48 8B 89') + d32(val['owner']) if owner_load else hexb('48 8B 4F 28 90 90 90')
            here = TEXT_VA + len(self.blob) + len(load) + 5
            self.blob += load + hexb('0F 29 44 24 40 E8') + struct.pack('<i', self.query[0] - (here + 5)) + PAD
        self.factory = factory = TEXT_VA + len(self.blob)
        if 'factory' not in skip:
            self.starts.add(factory)
            self.blob += hexb('48 83 EC 28 BA') + d32(v.fnv1a32(v.ITEM_REGISTRY)) + hexb('48 83 C4 28 C3') + PAD
        call = TEXT_VA + len(self.blob)
        self.starts.add(call)
        self.blob += b'\xe8' + struct.pack('<i', factory - (call + 5)) + hexb('49 89 87') + d32(val['registry']) + PAD
        if profile['target'] == 'enshrouded.exe' and 'context' not in skip:
            owner = TEXT_VA + len(self.blob)
            self.starts.add(owner)
            self.blob += (b'\xe8' + struct.pack('<i', call - (owner + 5)) + hexb('48 8B 8F') + d32(0x80) +
                          hexb('48 89 87') + d32(profile['resourceLayout']['mainActiveContextOffset']) + PAD)


def scene_run(profile, text):
    return v.scene_checks(profile, bytes(text.blob), TEXT_VA, text.starts)


class SceneChecks(unittest.TestCase):
    FIELDS = {('ecsWriteLayout', 'sceneLockOffset'), ('ecsReadLayout', 'sceneEntriesPointerOffset'),
              ('ecsReadLayout', 'sceneEntriesCountOffset'), ('ecsReadLayout', 'sceneEntryStride'),
              ('ecsReadLayout', 'sceneEntryUuidOffset'), ('ecsReadLayout', 'sceneEntryStateOffset'),
              ('ecsReadLayout', 'sceneEntryReadyState'), ('resourceLayout', 'contextItemRegistryOffset')}

    def fields(self, p):
        return self.FIELDS | ({('ecsReadLayout', 'clientSceneOwnerOffset')} if p['target'] == 'enshrouded.exe' else set())

    def test_the_ported_profiles_pass_on_their_own_code(self):
        for key, p in ALL.items():
            checks, shown = scene_run(p, SceneText(p))
            self.assertEqual(failures(checks), [], key)
            self.assertEqual(shown, {'%s.%s' % f for f in self.fields(p)}, key)

    def test_a_wrong_field_fails_the_check_that_names_it(self):
        for key, p in ALL.items():
            text = SceneText(p)
            for section, field in self.fields(p):
                wrong = copy.deepcopy(p)
                wrong[section][field] += 8
                failed = failures(scene_run(wrong, text)[0])
                self.assertTrue(any(field in line for line in failed), '%s %s: %s' % (key, field, failed))

    def test_a_query_or_factory_missing_or_twice_fails(self):
        p = PROFILES['client']
        for kind, name, words in (('skip', 'query', 'ready-entry query found once'), ('twice', 'query', 'ready-entry query found once'),
                                  ('skip', 'factory', 'factory found once')):
            failed = failures(scene_run(p, SceneText(p, **{kind: (name,)}))[0])
            self.assertTrue(any(words in line for line in failed), '%s %s: %s' % (kind, name, failed))

    def test_a_call_not_given_the_clients_scene_fails(self):
        p = PROFILES['client']
        failed = failures(scene_run(p, SceneText(p, owner_load=False))[0])
        self.assertTrue(any('client\'s Scene' in line for line in failed), failed)

    def test_a_scene_load_clobbered_before_the_call_is_not_proof(self):
        p = PROFILES['client']
        for between in (hexb('31 C9 90 90 90'),              # xor ecx, ecx
                        hexb('48 8B CB 90 90'),              # mov rcx, rbx
                        hexb('E8 00 00 00 00'),              # a call may clobber rcx
                        hexb('EB 03 90 90 90')):             # no straight-line argument flow
            text = SceneText(p)
            call = v.calls_to(bytes(text.blob), TEXT_VA, text.query[0])[0]
            k = call - TEXT_VA
            text.blob[k - 5:k] = between
            failed = failures(scene_run(p, text)[0])
            self.assertTrue(any("client's Scene" in line for line in failed), (between.hex(), failed))

    def test_a_different_contexts_item_registry_is_not_the_clients_active_context(self):
        p = PROFILES['client']
        text = SceneText(p)
        factory = text.factory
        call = TEXT_VA + len(text.blob)
        text.blob += b'\xe8' + struct.pack('<i', factory - (call + 5)) + hexb('48 89 87') + d32(472) + PAD
        wrong = copy.deepcopy(p)
        wrong['resourceLayout']['contextItemRegistryOffset'] = 472
        failed = failures(scene_run(wrong, text)[0])
        self.assertTrue(any('contextItemRegistryOffset' in line for line in failed), failed)

    def test_a_missing_active_context_constructor_refuses_the_client_registry(self):
        p = PROFILES['client']
        failed = failures(scene_run(p, SceneText(p, skip=('context',)))[0])
        self.assertTrue(any('active-context constructor' in line for line in failed), failed)
        self.assertTrue(any('contextItemRegistryOffset' in line for line in failed), failed)

    def test_the_uuid_must_be_16_bytes(self):
        p = PROFILES['server']
        text = SceneText(p)
        _, holes = v.compile_pattern(v.SCENE_QUERY)
        hi = TEXT_VA + dict((n, o) for n, _, o in holes)['uuid_hi']
        text.blob[text.query[0] - TEXT_VA + (hi - TEXT_VA)] += 8
        self.assertTrue(any('16-byte UUID' in line for line in failures(scene_run(p, text)[0])))


class Image:
    """read(rva, n) over a sparse image: the pieces validate.py's contract_checks reads."""

    BASE = 0x140000000

    def __init__(self):
        self.mem = {}

    def put(self, rva, data):
        for k, b in enumerate(data):
            self.mem[rva + k] = b

    def q(self, rva, value):
        self.put(rva, struct.pack('<Q', value))

    def read(self, rva, n):
        if any(rva + k not in self.mem for k in range(n)):
            return None
        return bytes(self.mem[rva + k] for k in range(n))


def contract_image(profile, reads=('BalancingRegistry',), writes=None, name=None):
    c = profile['serviceLayout']['contracts'][0]
    img, base = Image(), Image.BASE
    meta, slot, desc, fn = c['metadataRva'], c['registrySlotRva'], c['mutableSystemDescriptorRva'], c['mutableSystemFunctionRva']
    strings = 0x10
    qualified = (name or c['qualifiedType']).encode() + b'\0'
    img.put(strings, qualified)
    img.put(meta, bytes(0x60))
    img.q(meta + 0x20, base + strings)
    img.q(meta + 0x28, len(qualified) - 1)
    img.put(meta + 0x40, struct.pack('<I', c['size']))
    img.put(meta + 0x50, struct.pack('<I', c['qualifiedHash']))
    img.q(slot, base + meta)
    views = 0x400
    names = list(reads) + list(writes if writes is not None else [c['key']])
    for k, n in enumerate(names):
        at = 0x800 + 0x40 * k
        img.put(at, n.encode() + b'\0')
        img.q(views + 16 * k, base + at)
        img.q(views + 16 * k + 8, len(n))
    img.put(desc, bytes(0xc0))
    img.q(desc + 0x10, base + fn)
    img.q(desc + 0x98, base + views)
    img.q(desc + 0xa0, len(reads))
    img.q(desc + 0xb0, base + views + 16 * len(reads))
    img.q(desc + 0xb8, len(names) - len(reads))
    return img


class ContractChecks(unittest.TestCase):
    def run_checks(self, profile, img, starts=None):
        fn = profile['serviceLayout']['contracts'][0]['mutableSystemFunctionRva']
        return v.contract_checks(profile, img.read, Image.BASE, {fn} if starts is None else starts)

    def test_the_ported_profiles_pass_on_their_own_data(self):
        for key, p in ALL.items():
            self.assertEqual(failures(self.run_checks(p, contract_image(p))), [], key)

    def test_each_wrong_address_fails(self):
        for key, p in ALL.items():
            img = contract_image(p)
            for field in ('metadataRva', 'registrySlotRva', 'mutableSystemDescriptorRva', 'mutableSystemFunctionRva'):
                wrong = copy.deepcopy(p)
                wrong['serviceLayout']['contracts'][0][field] += 8
                failed = failures(self.run_checks(wrong, img, starts={p['serviceLayout']['contracts'][0]['mutableSystemFunctionRva']}))
                self.assertTrue(any(field in line for line in failed), '%s %s: %s' % (key, field, failed))

    def test_another_type_or_writer_fails(self):
        p = PROFILES['server']
        self.assertTrue(failures(self.run_checks(p, contract_image(p, name='keen::ecs::Other'))))
        self.assertTrue(failures(self.run_checks(p, contract_image(p, writes=['g38_daytime::Daytime']))))
        self.assertTrue(failures(self.run_checks(p, contract_image(p), starts=set())))


@unittest.skipUnless(os.environ.get('KILN_ENGINE_BINARIES'), 'KILN_ENGINE_BINARIES not set (read-only exe copies)')
class RealCopies(unittest.TestCase):
    def test_every_exact_build(self):
        # <KILN_ENGINE_BINARIES>/<side>-<build>/<target> for every sigdb/engine/<side>/<build>.json
        base = Path(os.environ['KILN_ENGINE_BINARIES'])
        for key, p in ALL.items():
            profile, exe = key + '.json', '%s-%s/%s' % (key.split('/')[0], key.split('/')[1], p['target'])
            done = subprocess.run([sys.executable, '-I', str(Path(v.__file__)), str(ROOT / 'sigdb/engine' / profile), str(base / exe)],
                                  capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout[-2000:])
            self.assertIn(': 0 failure(s)', done.stdout)


if __name__ == '__main__':
    unittest.main()
