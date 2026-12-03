#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Static seven-build parity and exact feature scope for skill-screen record captures. Never executes a game."""
import argparse
import copy
import json
import re
import sys
from pathlib import Path
sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
from peimg import Image
from sides import merged
from sigdb_check import Resolver


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--exe', type=Path, action='append', required=True)
    p.add_argument('--before', type=Path)
    p.add_argument('--parity', type=Path)
    args = p.parse_args()
    rows = ['build\tvalue\told\tnew\tfeature_changes']
    checks = 0
    for exe in args.exe:
        build = exe.parent.name
        side = build.split('-')[0]
        doc = merged(ROOT / f'sigdb/symbols/{side}.json')
        image = Image(exe)
        symbols, constants, features = Resolver(image, doc).run()
        if args.before:
            baseline = json.loads((args.before / (build + '.json')).read_text())
            changed = [f for f in features if baseline['features'].get(f) != features[f]]
            assert not changed, (build, changed)
            assert all(constants.get(n, {}).get('ok') and hex(constants[n]['value']) == v for n, v in baseline['constants'].items())
            checks += 2
        if side == 'server':
            assert 'skills/ui.rec_low' not in constants
            rows.append(f'{build}\tscreen captures\tn/a\tn/a\t0')
            checks += 1
            continue
        base = constants['skills/ui.records']['value']
        expected = {'skills/ui.records_bits_at': base + 8, 'skills/ui.records_cap_at': base + 16,
                    'skills/ui.records_keys_at': base + 40, 'skills/ui.records_values_at': base + 64,
                    'skills/ui.rec_level': 0x41, 'skills/ui.rec_low': 0x42, 'skills/ui.rec_unlocked': 0x43}
        for name, value in expected.items():
            assert constants.get(name, {}).get('ok') and constants[name]['value'] == value, (build, name, constants.get(name))
            assert 'value' not in doc['constants'][name], name
            old = value - base if name.endswith('_at') else value
            new = constants[name]['value'] - base if name.endswith('_at') else constants[name]['value']
            rows.append(f'{build}\t{name}\t{old:#x}\t{new:#x}\t0')
            checks += 2
        for probe in ['@skills/TreeUi.record', '@skills/TreeUi.map']:
            altered = copy.deepcopy(doc)
            altered['symbols'][probe]['find'] = [{'pattern': 'DE AD BE EF 11 22 33 44 55 66 77 88'}]
            _, lost, held = Resolver(image, altered).run()
            changed = {n for n in features if held[n] != features[n]}
            assert changed == {'skills.client_view'}, (build, probe, changed)
            # Writer refuses missing rec_level / map fields at runtime; it must not hold any shadow hook feature.
            required = 'skills/ui.rec_level' if probe.endswith('record') else 'skills/ui.records_keys_at'
            assert not lost.get(required, {}).get('ok')
            checks += 2
        altered = copy.deepcopy(doc)
        for symbol in altered['symbols'].values():
            for strategy in symbol.get('find', []):
                strategy['pattern'] = re.sub(r'\{skills/ui.rec_low:d8\}', '??', strategy.get('pattern', ''))
        _, lost, held = Resolver(image, altered).run()
        assert not lost.get('skills/ui.rec_low', {}).get('ok')
        assert held == features, (build, 'writer-only byte changed a sigdb feature')
        assert all('skills/ui.rec_low' not in f.get('constants', []) for f in doc['features'].values())
        checks += 3
        print(f'PASS {build}: seven historical record offsets; lost probes hold exactly client_view; lost low byte holds no hooks/reads', flush=True)
    if args.parity:
        args.parity.write_text('\n'.join(rows) + '\n')
    print(f'skill record sigdb: {checks} checks passed across {len(args.exe)} static exes')


if __name__ == '__main__':
    main()
