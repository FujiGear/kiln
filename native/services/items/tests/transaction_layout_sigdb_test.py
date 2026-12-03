#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prove the migrated transaction literals on explicitly supplied static exe copies, never by execution.

Run with --exe for each supported build. No installed-game defaults. Test-only historical values are the literal
contract being removed, not runtime fallbacks. A mutated accessor anchor must hold items.transaction; a mutated op-record
anchor (the emptied byte, or one of items.received's op captures) must leave its op constant unresolved (the service then
refuses only its op-list readers: transaction_layout.h) and every sigdb feature but items.received as it was.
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
ACCESSOR_PROBE = PROBES[0]
# Op-record anchors: the new emptied probe and items.received's capture of the stride (CommitEvents), the latter the
# example of a received-only anchor a game update may break without touching the transaction itself.
OP_ANCHORS = {'@items/InventoryRemoveItems.emptied': 'items/op.emptied', '@items/CommitEvents.arrivals': 'items/op.stride'}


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
        accessor_names = {n for n in EXPECTED if n.startswith('items/tx.')}
        assert ACCESSOR_PROBE in required['symbols'] and accessor_names <= set(required['constants'])
        assert not set(OP_ANCHORS) & set(required['symbols']), 'op-record anchors must not hold items.transaction'
        assert not (set(EXPECTED) - accessor_names) & set(required['constants']), 'op constants must not hold items.transaction'
        doc['features'][layout] = {'symbols': list(PROBES), 'constants': list(EXPECTED)}
        checks += 3
        symbols, constants, features = Resolver(image, doc).run()
        for name, expected in EXPECTED.items():
            got = constants.get(name, {})
            assert got.get('ok') and got['value'] == expected, f'{exe.parent.name}: {name}: {got}, expected {expected:#x}'
            assert 'value' not in doc['constants'].get(name, {}), f'{name} is compiled data, not a capture'
            checks += 1
        assert features[layout], f'{exe.parent.name}: transaction layout unexpectedly held'
        checks += 1
        # A missing accessor anchor must hold the transaction even when all old names still resolve. Delete only this
        # probe's pattern from the definitions: this models a rewritten body without changing any other feature's inputs.
        changed = copy.deepcopy(doc)
        changed['symbols'][ACCESSOR_PROBE]['find'] = [{'pattern': 'DE AD BE EF 11 22 33 44 55 66 77 88'}]
        _, _, held = Resolver(image, changed).run()
        assert not held[layout] and not held['items.transaction'], f'{exe.parent.name}: lost {ACCESSOR_PROBE} must hold transaction'
        checks += 1
        # A missing op-record anchor leaves its constant unresolved (the runtime's resolve_op_layout then refuses only
        # the op-list readers) and every other feature as it was: never items.transaction and its users.
        for probe, constant in OP_ANCHORS.items():
            changed = copy.deepcopy(doc)
            changed['symbols'][probe]['find'] = [{'pattern': 'DE AD BE EF 11 22 33 44 55 66 77 88'}]
            _, lost, held = Resolver(image, changed).run()
            assert not lost.get(constant, {}).get('ok'), f'{exe.parent.name}: lost {probe} must leave {constant} unresolved'
            moved = sorted(n for n in features if n not in (layout, 'items.received') and held.get(n) != features[n])
            assert not moved, f'{exe.parent.name}: lost {probe} changed {moved}'
            checks += 2
        print(f'PASS {exe.parent.name}: ten historical values unchanged; a lost accessor capture holds transaction, '
              f'a lost op capture only its constant', flush=True)
    print(f'transaction layout sigdb: {checks} checks passed across {len(args.exe)} static exes')


if __name__ == '__main__':
    main()
