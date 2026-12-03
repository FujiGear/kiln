#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prove the migrated transaction literals on explicitly supplied static exe copies, never by execution.

Run with --exe for each supported build. No installed-game defaults. Test-only historical values are the literal
contract being removed, not runtime fallbacks. Mutated capture anchors must hold items.transaction.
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
    'items/tx.attributes': 0x78,
    'items/tx.owner': 0x90,
    'items/tx.slot_selection': 0xe8,
    'items/tx.empty_state': 0xa0,
    'items/op.type': 0x26,
    'items/op.item': 8,
    'items/op.amount': 0x24,
    'items/op.pide': 0x20,
    'items/op.emptied': 0x30,
    'items/op.stride': 0x34,
}
PROBES = ('@items/InventoryTxInit.accessors', '@items/InventoryRemoveItems.emptied')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, action='append', required=True)
    args = parser.parse_args()
    checks = 0
    for exe in args.exe:
        side = 'server' if 'server' in exe.name else 'client'
        image = Image(exe)
        doc = merged(ROOT / f'sigdb/symbols/{side}.json')
        # The oldest client already holds items.transaction for unrelated missing bindings. Test the migrated
        # capture layer independently, while retaining the actual transaction dependency check below.
        layout = 'test.items.transaction.layout'
        required = doc['features']['items.transaction']
        assert set(PROBES) <= set(required['symbols'])
        assert set(EXPECTED) <= set(required['constants'])
        doc['features'][layout] = {'symbols': list(PROBES), 'constants': list(EXPECTED)}
        checks += 2
        symbols, constants, features = Resolver(image, doc).run()
        for name, expected in EXPECTED.items():
            got = constants.get(name, {})
            assert got.get('ok') and got['value'] == expected, f'{exe.parent.name}: {name}: {got}, expected {expected:#x}'
            assert 'value' not in doc['constants'].get(name, {}), f'{name} is compiled data, not a capture'
            checks += 1
        assert features[layout], f'{exe.parent.name}: transaction layout unexpectedly held'
        checks += 1
        # Missing anchors must hold the transaction even when all old names still resolve. Delete only this probe's
        # pattern from the definitions: this models a rewritten body without changing any other feature's inputs.
        for probe in PROBES:
            changed = copy.deepcopy(doc)
            changed['symbols'][probe]['find'] = [{'pattern': 'DE AD BE EF 11 22 33 44 55 66 77 88'}]
            _, _, held = Resolver(image, changed).run()
            assert not held[layout] and not held['items.transaction'], f'{exe.parent.name}: lost {probe} must hold transaction'
            checks += 1
        print(f'PASS {exe.parent.name}: ten historical values unchanged; missing capture holds transaction', flush=True)
    print(f'transaction layout sigdb: {checks} checks passed across {len(args.exe)} static exes')


if __name__ == '__main__':
    main()
