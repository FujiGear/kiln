#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check REPL's migrated layouts against explicit static executable copies; never run the game.

Run with --exe for each supported build (no installed-game defaults). Per exe: every migrated value resolves from a
capture to its historical value (no fixed fallback), and a lost capture anchor holds exactly the sigdb features that
read it and nothing else: never repl.observe for the state map's probes (anchored in items' hash-map readers; kiln.repl
then refuses only peer_entities, captured_layout.h) and no feature at all for spawn/record.template (send watches and
captures refuse alone).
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

EXPECTED = {
    'repl/writer_args.world': 8,
    'repl/writer_args.entry': 0x18,
    'repl/writer_args.ctx': 0x20,
    'repl/writer_args.tick': 0x38,
    'repl/writer_args.seq': 0x3c,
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
# The sigdb features a lost probe must hold (where the side declares them), and only these.
WRITER = {'repl.observe', 'repl.loopback'}
INDEX = {'repl.observe', 'repl.loopback', 'repl.client'}
MAP = {'repl.filter', 'repl.loopback'}
FILTER = {'repl.filter'}
HOLDS = {
    '@repl/literals.writer': WRITER, '@repl/literals.writer_ctx': WRITER, '@repl/literals.writer_tick': WRITER,
    '@repl/literals.writer_seq': WRITER, '@repl/literals.ctx_unchanged': WRITER,
    '@repl/literals.index_offsets': INDEX, '@repl/literals.index_whole': INDEX,
    '@repl/literals.ctx_map': MAP, '@repl/literals.map': MAP, '@repl/literals.map_keys': MAP,
    '@repl/literals.map_values': MAP,
    '@repl/literals.ctx_pool': FILTER, '@repl/literals.snap_registry': FILTER, '@repl/literals.snap_tick': FILTER,
    '@repl/literals.snap_record': FILTER,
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
        probes = sorted(n for n in doc['symbols'] if n.startswith('@repl/literals.'))
        assert probes == sorted(HOLDS), f'{exe.parent.name}: probes {probes} != {sorted(HOLDS)}'
        assert 'repl/writer_args.channel' not in doc['constants'], 'the channel byte is read by nothing: no capture'
        # spawn/record.template and the state map are read by one part of repl.observe each: no input of the feature.
        observe = set(doc['features']['repl.observe']['constants']) | set(doc['features']['repl.observe']['symbols'])
        stray = observe & ({'spawn/record.template', 'repl/ctx.state_map'} | {n for n in EXPECTED if n.startswith('repl/map.')}
                           | {p for p, held in HOLDS.items() if 'repl.observe' not in held})
        assert not stray, f'{exe.parent.name}: repl.observe must not depend on {sorted(stray)}'
        checks += 3

        # Reuse the independently resolved bindings of everything but this batch's capture layer (no whole-exe scans
        # for unchanged anchors), then lose one probe at a time and compare every feature with the same baseline.
        def layered(lost=None):
            changed = copy.deepcopy(doc)
            if lost:
                changed['symbols'][lost]['find'] = [{'pattern': 'DE AD BE EF 11 22 33 44 55 66 77 88'}]
            changed['symbols'] = {n: d for n, d in changed['symbols'].items() if n in HOLDS}
            changed['constants'] = {n: d for n, d in changed['constants'].items() if n in EXPECTED}
            resolver = Resolver(image, changed)
            for n, result in syms.items():
                if n not in HOLDS:
                    resolver.symbols[n] = result
                    resolver.state[n] = 2
            for n, result in consts.items():
                if (n not in EXPECTED or n == 'spawn/record.template') and result.get('ok'):
                    resolver.const_votes[n] = [(result['value'], 'unchanged baseline')]
            return resolver.run()[2]

        base = layered()
        assert base == feats, f'{exe.parent.name}: the layered baseline differs from the full resolution'
        checks += 1
        for probe, held in HOLDS.items():
            after = layered(probe)
            moved = {n for n in base if after[n] != base[n]}
            want = {n for n in held if n in base}
            assert want and all(base[n] for n in want), f'{exe.parent.name}: {probe}: {sorted(want)} not on at baseline'
            assert moved == want, f'{exe.parent.name}: lost {probe} changed {sorted(moved)}, expected {sorted(want)}'
            checks += 1
        print(f'PASS {exe.parent.name}: {len(EXPECTED)} historical values unchanged; each lost probe holds exactly its '
              f'readers', flush=True)
    print(f'repl layout sigdb: {checks} checks passed across {len(args.exe)} static exes')


if __name__ == '__main__':
    main()
