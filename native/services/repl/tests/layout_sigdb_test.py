#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check REPL's migrated layouts against explicit static executable copies; never run the game."""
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

EXPECTED = {
    'repl/writer_args.world': 8,
    'repl/writer_args.entry': 0x18,
    'repl/writer_args.ctx': 0x20,
    'repl/writer_args.tick': 0x38,
    'repl/writer_args.seq': 0x3c,
    'repl/writer_args.channel': 0x41,
    'repl/ctx.state_map': 0x858,
    'repl/ctx.unchanged': 0x8db78,
    'repl/map.bits': 8,
    'repl/map.cap': 0x10,
    'repl/map.keys': 0x28,
    'repl/map.values': 0x40,
    'repl/map.count': 0x54,
    'repl/state_index.offsets': 0x280,
    'repl/state_index.whole_set': 0x780,
    'spawn/record.template': 0x28,
    'repl/ctx.player_pool': 0x8da20,
    'repl/snap_args.registry': 0x10,
    'repl/snap_args.tick': 0x20,
    'repl/snap_args.record': 0x28,
}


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
        for name, value in EXPECTED.items():
            got = consts.get(name, {})
            assert got.get('ok') and got['value'] == value, f'{exe.parent.name}: {name}: {got}, expected {value:#x}'
            assert 'value' not in doc['constants'].get(name, {}), f'{name}: fixed fallback, not a capture'
            checks += 2
        # Each new capture must be an explicit feature dependency, not merely a best-effort startup read.
        probes = [n for n in doc['symbols'] if n.startswith('@repl/literals.')]
        assert probes
        for probe in probes:
            users = [n for n, d in doc['features'].items() if probe in d.get('symbols', [])]
            assert users, f'{probe}: no feature dependency'
            changed = copy.deepcopy(doc)
            changed['symbols'][probe]['find'] = [{'pattern': 'DE AD BE EF 11 22 33 44 55 66 77 88'}]
            # Reuse the independently resolved old bindings, changing only this batch's capture layer. This keeps
            # the full feature dependency graph while avoiding sixteen whole-exe scans for unchanged anchors.
            changed['symbols'] = {n: d for n, d in changed['symbols'].items() if n in probes}
            changed['constants'] = {n: d for n, d in changed['constants'].items() if n in EXPECTED}
            resolver = Resolver(image, changed)
            for n, result in syms.items():
                if n not in probes:
                    resolver.symbols[n] = result
                    resolver.state[n] = 2
            for n, result in consts.items():
                if n not in EXPECTED or n == 'spawn/record.template':
                    if result.get('ok'):
                        resolver.const_votes[n] = [(result['value'], 'unchanged baseline')]
            _, _, held = resolver.run()
            for name in users:
                assert not held[name], f'{exe.parent.name}: {name}: missing {probe} must hold'
                checks += 1
        print(f'PASS {exe.parent.name}: {len(EXPECTED)} historical values unchanged; missing probes hold dependents', flush=True)
    print(f'repl layout sigdb: {checks} checks passed across {len(args.exe)} static exes')


if __name__ == '__main__':
    main()
