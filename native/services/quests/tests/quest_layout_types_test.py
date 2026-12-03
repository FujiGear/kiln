#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prove the layouts kiln-quests reads by name (since 0.2.0-dev.32.15) on explicitly supplied static exe copies, never
by execution: every row of questbuild.cpp's layout tables resolves on each build as kiln_game_enum.hpp resolves it,
with the width Kiln reads; every build gives the same value; that value is the fixture's (quest_layout_fixture.h,
which the host tests build with) and the literal it replaced. quests/blob.count is captured from the game's code on
each build and is no feature's input: a missing capture changes no feature (the layout parts that read it refuse with
the name, quest_layout_test.cpp; kiln.knowledge's object lists too). The flame's (flame.cpp flame_layout): the Level
component's fields and ServerProgressSystem's by name, AttrFind's result and AttributeInfo's slot captured, the same
on every build and equal to the literals they replaced; a missing capture holds exactly quests.flame, nothing else.

    python3 native/services/quests/tests/quest_layout_types_test.py --exe <copy>/enshrouded.exe [--exe ...]

No installed-game defaults; the reflection is read in memory (tools/kfc refl.extract), nothing is cached.
"""
import argparse
import copy
import re
import sys
from pathlib import Path

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
sys.path.insert(0, str(ROOT / 'tools/kfc'))
from peimg import Image  # noqa: E402
from sides import merged  # noqa: E402
from sigdb_check import Resolver  # noqa: E402
from kfc.refl import extract  # noqa: E402

K_TYPEDEF, K_STRUCT, K_ENUM, K_BM64 = 0x11, 0x12, 0x0C, 0x10
PROBE = '@quests/StaticFind.blob'
FLAME = 'quests.flame'
FLAME_PROBES = ('@players/AttrFind.result', '@players/AttrInfo.slot')
# flame.cpp flame_layout: (type, field) -> (offset, size) as 0.2.0-dev.32.13 compiled them in (+0, +4, [6], [7] of the
# component, the cap word at +1 = dataStorage's second u32, ServerProgressSystem +0x10 / +0x14)
FLAME_FIELDS = {
    ('keen::ecs::AttributeComponent', 'rootId'): (0, 4), ('keen::ecs::AttributeComponent', 'storageOffset'): (4, 2),
    ('keen::ecs::AttributeComponent', 'flags'): (6, 1), ('keen::ecs::AttributeComponent', 'storageCount'): (7, 1),
    ('keen::ecs::ServerProgressSystem', 'progressEntity'): (0x10, 4),
    ('keen::ecs::ServerProgressSystem', 'progressLevel'): (0x14, 4),
    ('keen::ecs::Level', 'dataStorage'): (8, 8),
}
FLAME_CONSTANTS = {'players/attr_find.info': 8, 'players/attr_info.slot': 0xc}
# The literals 0.2.0-dev.32.13 compiled in (questbuild.cpp/.h), by the layout member that replaces them.
REPLACED = {
    'blob_count': 4, 'world_obj': 12, 'player_obj': 24, 'know_player': 0x18, 'quest_size': 44, 'step_size': 72,
    'npc_size': 136, 'init_size': 68, 'transition_size': 64, 'farewell_size': 64, 'option_size': 68,
    'dialog_resource': 0x14, 'kt_bool': 0, 'kt_counter': 1, 'kt_flags': 2, 'qt_extern': 0, 'qt_bool': 1, 'qt_count': 2,
    'qt_flag': 3, 'cmp_greater': 0, 'cmp_less': 1, 'cmp_equals': 2, 'query_size': 12, 'npc_debug_name': 0x80,
}


def tables():
    s = (HERE.parent / 'questbuild.cpp').read_text()

    def body(name):
        return re.search(r'const \w+ ' + name + r'\[\] = \{(.*?)\n\};', s, re.S).group(1)
    return {
        'const': re.findall(r'\{[^{}]*?"([^"]+)", &Layout::(\w+)\}', body('kConstRows')),
        'size': re.findall(r'\{[^{}]*?"([^"]+)", &Layout::(\w+)\}', body('kSizeRows')),
        'field': re.findall(r'\{[^{}]*?"([^"]+)", "([^"]+)", (k\w+), &Layout::(\w+)\}', body('kFieldRows')),
        'base': re.findall(r'\{[^{}]*?"([^"]+)", "([^"]+)"\}', body('kBaseRows')),
        'enum': re.findall(r'\{[^{}]*?"([^"]+)", "([^"]+)", &Layout::(\w+)\}', body('kEnumRows')),
    }


def fixture():
    s = (HERE / 'quest_layout_fixture.h').read_text()

    def body(name):
        return re.search(r'k' + name + r'\[\] = \{(.*?)\n\};', s, re.S).group(1)
    return {
        'const': {n: int(v) for n, v in re.findall(r'\{"([^"]+)", (\d+)\}', body('Constants'))},
        'size': {t: int(v) for t, v in re.findall(r'\{"([^"]+)", (\d+)\}', body('Sizes'))},
        'field': {(t, f): (int(a), int(z)) for t, f, a, z in re.findall(r'\{"([^"]+)", "([^"]+)", (\d+), (\d+)\}', body('Fields'))},
        'base': dict(re.findall(r'\{"([^"]+)", "([^"]+)"\}', body('Bases'))),
        'enum': {(t, n): int(v) for t, n, v in re.findall(r'\{"([^"]+)", "([^"]+)", (-?\d+)\}', body('Values'))},
    }


class Types:
    """What kiln.types answers on one build (kiln_game_enum.hpp: field, type_size, value; KilnTypeInfo.inner)."""

    def __init__(self, exe):
        self.by = {t['name']: t for t in extract(exe)['types']}

    def strip(self, name):
        t = self.by.get(name)
        for _ in range(8):
            if t is None or t['kind'] != K_TYPEDEF:
                return t
            t = self.by.get(t['inner'])
        return None

    def size(self, name):
        t = self.by.get(name)
        return t['size'] if t else 0

    def field(self, type_, name):
        st = self.strip(type_)
        if not st or st['kind'] != K_STRUCT:
            return None
        for f in st.get('fields', []):
            if f['name'] == name:
                ft = self.strip(f['type'])
                return None if ft is None else (f['offset'], ft['size'])
        return None

    def base(self, name):
        t = self.by.get(name)
        return t['inner'] if t and t['kind'] == K_STRUCT else None

    def value(self, type_, name):
        t = self.strip(type_)
        if not t or not K_ENUM <= t['kind'] <= K_BM64:
            return -1
        return next((v['value'] for v in t.get('values', []) if v['name'] == name), -1)


def width_ok(width, size, blob, query):
    return {'kByte': size >= 1, 'kWord': size == 4, 'kBlob': size >= blob + 4, 'kQueryData': query and size == query,
            'kRef': size == 16, 'kAny': True}[width]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, action='append', required=True)
    args = parser.parse_args()
    rows, fix = tables(), fixture()
    assert all(rows.values()), 'questbuild.cpp layout tables did not parse'
    checks, seen = 0, {}
    for exe in args.exe:
        build = exe.parent.name
        side = 'server' if 'server' in build else 'client'
        image = Image(exe)
        doc = merged(ROOT / f'sigdb/symbols/{side}.json')
        inputs = {f: set(v.get('symbols', [])) | set(v.get('constants', [])) for f, v in doc['features'].items()}
        assert not [f for f, names in inputs.items() if names & {PROBE, 'quests/blob.count'}], \
            'quests/blob.count is read by layout parts that check it themselves: no feature takes it'
        assert [f for f, names in inputs.items() if names & (set(FLAME_PROBES) | set(FLAME_CONSTANTS))] == [FLAME], \
            'the flame captures are inputs of quests.flame alone (flame.cpp is their only reader)'
        assert 'value' not in doc['constants']['quests/blob.count'], 'quests/blob.count is a capture, not compiled data'
        test, flame_test = 'test.quests.layout', 'test.quests.flame'
        held_by = lambda held: {f for f in features if f not in (test, flame_test) and held[f] != features[f]}  # noqa: E731
        doc['features'][test] = {'symbols': [PROBE], 'constants': ['quests/blob.count']}
        assert set(FLAME_PROBES) <= set(doc['features'][FLAME]['symbols'])
        assert set(FLAME_CONSTANTS) <= set(doc['features'][FLAME]['constants'])
        doc['features'][flame_test] = {'symbols': list(FLAME_PROBES), 'constants': list(FLAME_CONSTANTS)}
        _, constants, features = Resolver(image, doc).run()
        got = {}
        for name, member in rows['const']:
            c = constants.get(name, {})
            assert c.get('ok'), f'{build}: {name}: {c}'
            got[member] = c['value']
            checks += 1
        assert features[test], f'{build}: the blob capture did not resolve'
        assert features[flame_test] and features[FLAME], f'{build}: the flame captures did not resolve'
        for name, value in FLAME_CONSTANTS.items():
            c = constants.get(name, {})
            assert c.get('ok') and c['value'] == value, f'{build}: {name}: {c}, the replaced literal was {value:#x}'
            assert 'value' not in doc['constants'][name], f'{name} is a capture, not compiled data'
            got['flame:' + name] = c['value']
            checks += 1
        for probe in FLAME_PROBES:
            changed = copy.deepcopy(doc)
            changed['symbols'][probe]['find'] = [{'pattern': 'DE AD BE EF 11 22 33 44 55 66 77 88'}]
            _, _, held = Resolver(image, changed).run()
            assert not held[flame_test] and held_by(held) == {FLAME}, \
                f'{build}: a lost {probe} must hold exactly {FLAME}, it holds {sorted(held_by(held))}'
            checks += 1
        # a rewritten lookup: the capture is gone and no feature changes (the builders refuse alone: quest_layout_test)
        changed = copy.deepcopy(doc)
        changed['symbols'][PROBE]['find'] = [{'pattern': 'DE AD BE EF 11 22 33 44 55 66 77 88'}]
        _, held_c, held = Resolver(image, changed).run()
        assert not held[test] and not held_c.get('quests/blob.count', {}).get('ok'), f'{build}: the blob capture is not lost'
        assert not held_by(held), f'{build}: a lost blob capture must hold no feature, it holds {sorted(held_by(held))}'
        checks += 2

        types = Types(exe)
        blob, query = got['blob_count'], types.size('keen::KnowledgeQueryData')
        for t, member in rows['size']:
            got[member] = types.size(t)
            assert got[member] and got[member] == fix['size'][t], f'{build}: sizeof {t} = {got[member]}'
            checks += 1
        for t, f, width, member in rows['field']:
            r = types.field(t, f)
            assert r is not None, f'{build}: {t}.{f} is missing'
            assert width_ok(width, r[1], blob, query), f'{build}: {t}.{f} is {r[1]} bytes ({width})'
            assert r == fix['field'][(t, f)], f'{build}: {t}.{f} = {r}, fixture {fix["field"][(t, f)]}'
            got[member] = r[0]
            checks += 1
        for t, b in rows['base']:
            assert types.base(t) == b == fix['base'][t], f'{build}: {t} derives from {types.base(t)}'
            checks += 1
        for t, n, member in rows['enum']:
            got[member] = types.value(t, n)
            assert 0 <= got[member] <= 255 and got[member] == fix['enum'][(t, n)], f'{build}: {t}::{n} = {got[member]}'
            checks += 1
        for (t, f), want in FLAME_FIELDS.items():
            assert types.field(t, f) == want, f'{build}: {t}.{f} = {types.field(t, f)}, the replaced literal was {want}'
            got[f'flame:{t}.{f}'] = want
            checks += 1
        assert types.base('keen::ecs::Level') == 'keen::ecs::UInt32Attribute'
        assert types.base('keen::ecs::UInt32Attribute') == 'keen::ecs::AttributeComponent'
        assert types.value('keen::ecs::AttributeFlags', 'Initialized') == 0  # the bit 1 << 0 that [6] & 1 tested
        checks += 3
        assert got['blob_count'] == fix['const']['quests/blob.count']
        assert types.field('keen::WorldKnowledgeMap', 'keys') == types.field('keen::PlayerKnowledgeMap', 'keys')
        assert types.size('keen::KnowledgeId') == 4 and types.size('keen::LocaTagId') == 4
        for member, value in REPLACED.items():
            assert got[member] == value, f'{build}: {member} = {got[member]}, the replaced literal was {value}'
            checks += 1
        for other, values in seen.items():
            assert values == got, f'{build} differs from {other}: ' + str({k: (v, values[k]) for k, v in got.items() if values[k] != v})
        seen[build] = got
        print(f'PASS {build}: {len(got)} layout values = fixture = the replaced literals; a lost blob capture holds no '
              f'feature, a lost flame capture exactly {FLAME}', flush=True)
    print(f'quest layout: {checks} checks passed across {len(args.exe)} static exes, all identical')


if __name__ == '__main__':
    main()
