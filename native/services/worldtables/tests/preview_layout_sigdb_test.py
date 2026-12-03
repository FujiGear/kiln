#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Static check of kiln.worldtables' large shape previews (K11, since 0.2.0-dev.32.16) on explicitly supplied exe copies, never by
execution: sigdb/symbols/client.d/shape-preview.json resolves on every client with the values preview.cpp relies on, and its
scope is exact (S5): worldtables.preview_layout holds exactly its own symbols and constants, no other feature reads one of them,
and a lost probe holds worldtables.preview_layout and nothing else. A server declares none of it (a server draws no previews).

    python3 -I native/services/worldtables/tests/preview_layout_sigdb_test.py \\
        --exe <binaries>/client-26430625/enshrouded.exe --exe <binaries>/client-27054636/enshrouded.exe \\
        --exe <binaries>/client-27063612/enshrouded.exe --exe <binaries>/client-27093864/enshrouded.exe \\
        --exe <binaries>/server-27094742/enshrouded.exe
"""
import argparse
import copy
import json
import sys
from pathlib import Path
sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
from peimg import Image
from sides import merged
from sigdb_check import Resolver

FEATURE = 'worldtables.preview_layout'
FRAGMENT = ROOT / 'sigdb/symbols/client.d/shape-preview.json'
# What the clients of 2026-12 have (docs/re/building.md 1.7): the same on all four; preview::check relates them at run time.
EXPECTED = {
    'worldtables/preview.data': 0x20, 'worldtables/preview.count': 0x28, 'worldtables/preview.capacity': 0x30,
    'worldtables/preview.allocator': 0x40, 'worldtables/preview.inline': 0x48, 'worldtables/preview.inline_cap': 0x400,
    'worldtables/preview.inline_bytes': 0x800, 'worldtables/preview.bits': 0x848, 'worldtables/preview.bits_capacity': 0x850,
    'worldtables/preview.bits_allocator': 0x858, 'worldtables/preview.bits_inline': 0x860, 'worldtables/preview.bits_inline_cap': 0x400,
    'worldtables/rotate.allocator': 0x40, 'worldtables/alloc.alloc': 8, 'worldtables/alloc.free': 0x10, 'worldtables/alloc.tag': 1,
}
SYMBOLS = ['worldtables/PreviewSizeCheck', 'worldtables/PreviewRotate', '@worldtables/PreviewStorage', '@worldtables/PreviewRelease',
           'worldtables/PreviewResize', '@worldtables/PreviewResizeAlloc', 'worldtables/PreviewAllocCall', '@worldtables/PreviewAllocSlot']
PROBES = [s for s in SYMBOLS if s in json.loads(FRAGMENT.read_text())['symbols']]  # the ones with patterns of their own


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, action='append', required=True)
    args = parser.parse_args()
    checks = 0
    clients = 0
    for exe in args.exe:
        side = 'server' if 'server' in exe.parent.name else 'client'
        doc = merged(ROOT / f'sigdb/symbols/{side}.json')
        names = set(SYMBOLS) | set(EXPECTED)
        if side == 'server':
            assert FEATURE not in doc['features'], f'{exe.parent.name}: a server declares {FEATURE}'
            assert not names & (set(doc['symbols']) | set(doc['constants'])), f'{exe.parent.name}: a server declares preview captures'
            checks += 2
            print(f'PASS {exe.parent.name}: no shape preview declared on a server', flush=True)
            continue
        clients += 1
        # exact scope: the feature holds exactly its own captures, and no other feature reads one of them
        own = doc['features'][FEATURE]
        assert sorted(own['symbols']) == sorted(SYMBOLS), f'{FEATURE} symbols: {own["symbols"]}'
        assert sorted(own['constants']) == sorted(EXPECTED), f'{FEATURE} constants: {own["constants"]}'
        for name, feature in doc['features'].items():
            if name == FEATURE:
                continue
            shared = names & (set(feature.get('symbols', [])) | set(feature.get('constants', [])))
            assert not shared, f'{name} reads preview captures {sorted(shared)}: they gate {FEATURE} only'
        checks += 3
        image = Image(exe)
        symbols, constants, features = Resolver(image, doc).run()
        assert features[FEATURE], f'{exe.parent.name}: {FEATURE} held'
        for name, value in EXPECTED.items():
            got = constants.get(name, {})
            assert got.get('ok') and got['value'] == value, f'{exe.parent.name}: {name}: {got}, expected {value:#x}'
            assert 'value' not in doc['constants'].get(name, {}), f'{name} is a capture, not compiled data'
            checks += 1
        for name in SYMBOLS:
            assert symbols.get(name, {}).get('ok'), f'{exe.parent.name}: {name}: {symbols.get(name)}'
            checks += 1
        # a probe a game update breaks holds the preview and nothing else
        for probe in PROBES:
            changed = copy.deepcopy(doc)
            changed['symbols'][probe]['find'] = [{'pattern': 'DE AD BE EF 11 22 33 44 55 66 77 88'}]
            _, _, held = Resolver(image, changed).run()
            assert not held[FEATURE], f'{exe.parent.name}: a lost {probe} must hold {FEATURE}'
            moved = sorted(n for n in features if n != FEATURE and held.get(n) != features[n])
            assert not moved, f'{exe.parent.name}: a lost {probe} changed {moved}'
            checks += 2
        print(f'PASS {exe.parent.name}: {FEATURE} on with the 16 values; each of {len(PROBES)} lost probes holds it alone', flush=True)
    assert clients, 'give at least one client exe'
    print(f'preview layout sigdb: {checks} checks passed across {len(args.exe)} static exes')


if __name__ == '__main__':
    main()
