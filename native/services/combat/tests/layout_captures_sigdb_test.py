#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check kiln.combat's captured layouts against explicit static executable copies; never run the game.

Run with --exe for each supported build (no installed-game defaults). Since 0.2.0-dev.32.16 two layouts kiln.combat
compiled in come from the game's own code: the attribute layout the health and attribute reads use
(@combat/AttrAdd.layout, in the game's add-to-attribute) and the variable offset the player-against-player natives read
(@combat/pvp.IsEnemy.args, in the game's isEnemy native). Per exe: each capture resolves to its historical value (no
fixed fallback), is an input only of the features whose code reads it, and losing its probe holds exactly those
features and nothing else.
"""
import argparse
import copy
import sys
from pathlib import Path
sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
from peimg import Image
from sides import merged
from sigdb_check import Resolver

# probe -> (the values kiln.combat compiled in before 0.2.0-dev.32.16, the features whose code reads them)
PROBES = {
    # engine.cpp: AttributeComponent storageOffset +4, flags +6 (bit 0 initialised), storageCount +7; the attribute
    # descriptor's u16 index +0xC. Read by every health and attribute read and write (combat.health's code).
    '@combat/AttrAdd.layout': ({'combat/attr.desc_slot': 0xC, 'combat/attr.storage': 4, 'combat/attr.flags': 6,
                                'combat/attr.count': 7}, {'combat.health'}),
    # hostility_core.h Vars::var: ImpactVariable.offsetInBytes +0x0e (24-byte entries). Read by all five wrapped
    # natives (combat.pvp: isEnemy, isFriend, filterFriends; combat.pvp.masks: filterFaction, hasFaction).
    '@combat/pvp.IsEnemy.args': ({'combat/pvp.var_offset': 0x0E}, {'combat.pvp', 'combat.pvp.masks'}),
}
CAPTURED = {n for values, _ in PROBES.values() for n in values}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--exe', type=Path, action='append', required=True)
    args = ap.parse_args()
    checks = 0
    for exe in args.exe:
        side = 'server' if 'server' in exe.name else 'client'
        doc = merged(ROOT / f'sigdb/symbols/{side}.json')
        image = Image(exe)
        syms, consts, feats = Resolver(image, doc).run()
        for probe, (values, readers) in PROBES.items():
            for name, value in values.items():
                got = consts.get(name, {})
                assert got.get('ok') and got['value'] == value, f'{exe.parent.name}: {name}: {got}, expected {value:#x}'
                assert 'value' not in doc['constants'].get(name, {}), f'{name}: fixed fallback, not a capture'
                checks += 2
            # inputs of the features whose code reads them, of no other feature
            found = {f for f, d in doc['features'].items()
                     if (set(d.get('constants', [])) & set(values)) or probe in d.get('symbols', [])}
            assert found == readers, f'{exe.parent.name}: {probe}: inputs of {sorted(found)}, expected {sorted(readers)}'
            for f in readers:
                d = doc['features'][f]
                assert set(values) <= set(d['constants']) and probe in d['symbols'], f'{exe.parent.name}: {f} inputs'
            checks += 1

        # Reuse the independently resolved bindings of everything but these capture layers (no whole-exe scans for
        # unchanged anchors), then lose one probe at a time and compare every feature with the same baseline.
        def layered(lost=None):
            changed = copy.deepcopy(doc)
            if lost:
                changed['symbols'][lost]['find'] = [{'pattern': 'DE AD BE EF 11 22 33 44 55 66 77 88'}]
            changed['symbols'] = {n: d for n, d in changed['symbols'].items() if n in PROBES}
            changed['constants'] = {n: d for n, d in changed['constants'].items() if n in CAPTURED}
            resolver = Resolver(image, changed)
            for n, result in syms.items():
                if n not in PROBES:
                    resolver.symbols[n] = result
                    resolver.state[n] = 2
            for n, result in consts.items():
                if n not in CAPTURED and result.get('ok'):
                    resolver.const_votes[n] = [(result['value'], 'unchanged baseline')]
            return resolver.run()[2]

        base = layered()
        assert base == feats, f'{exe.parent.name}: the layered baseline differs from the full resolution'
        checks += 1
        for probe, (_, held) in PROBES.items():
            after = layered(probe)
            moved = {n for n in base if after[n] != base[n]}
            want = {n for n in held if n in base}
            assert want and all(base[n] for n in want), f'{exe.parent.name}: {probe}: {sorted(want)} not on at baseline'
            assert moved == want, f'{exe.parent.name}: lost {probe} changed {sorted(moved)}, expected {sorted(want)}'
            checks += 1
        print(f'PASS {exe.parent.name}: {len(CAPTURED)} historical values unchanged; each lost probe holds exactly '
              f'its readers', flush=True)
    print(f'combat layout captures sigdb: {checks} checks passed across {len(args.exe)} static exes')


if __name__ == '__main__':
    main()
