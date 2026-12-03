#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Batch 2: historical payment/fill/recipe values from static exe copies; lost anchors stay reader-local."""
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
    'stations/tx.bases': 0x68, 'stations/tx.arg4': 0x70, 'stations/tx.position': 0x80,
    'stations/tx.mode': 0xb1, 'stations/setup.bases': 0xd8, 'stations/setup.position': 0xe0,
    'stations/setup.network_fuel': 0x68, 'items/tx.flags': 0xb0,
    'crafting/bases.players': 0x10, 'crafting/player.permissions': 0x9d, 'players/info.handle': 4,
    'items/recipe.workshop': 0x24, 'items/recipe.levels': 0x80, 'items/recipe.npcs': 0x8c,
    'items/recipe.station_npcs': 0x18, 'items/recipe.station_has_npcs': 0x1a,
    'stations/stack.item': 0x10, 'stations/stack.count': 0x14, 'stations/stack.size': 24,
}
PLAYER_READERS = {'crafting.sources', 'items.lock_sources', 'crafting.respec_sources', 'crafting.build_sources'}
# These anchors supply service-local layouts, never broad transaction/primitive feature dependencies.
LOCAL = {
    '@stations/InventoryTxInit.stock': ('stations/tx.bases', set()),
    'stations/InventoryTxInitPosition': ('stations/tx.position', set()),
    '@stations/InventoryTxInit.mode': ('stations/tx.mode', set()),
    '@stations/InventoryTxInit.network_fuel': ('stations/setup.network_fuel', set()),
    # Every reader of the player record: the links themselves and the lock, respec and building payments that check them.
    '@crafting/BaseStockForPlayer.players': ('crafting/bases.players', PLAYER_READERS),
    '@crafting/PlayerPermissions.fields': ('crafting/player.permissions', PLAYER_READERS),
    '@items/RecipeApply.requirements': ('items/recipe.workshop', {'items.recipe'}),
    '@items/RecipeRequirements.fields': ('items/recipe.npcs', {'items.recipe'}),
    '@stations/InventoryPay.count': ('stations/stack.count', set()),
}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--exe', type=Path, action='append', required=True)
    args = ap.parse_args()
    checks = 0
    for exe in args.exe:
        side = 'server' if 'server' in exe.name else 'client'
        image = Image(exe)
        doc = merged(ROOT / f'sigdb/symbols/{side}.json')
        _, constants, features = Resolver(image, doc).run()
        for name, expected in EXPECTED.items():
            value = constants.get(name, {})
            assert value.get('ok') and value['value'] == expected, f'{exe.parent.name}: {name}: {value}, expected {expected:#x}'
            if name != 'items/tx.flags':
                assert 'value' not in doc['constants'].get(name, {}), f'{name} needs code captures, not a fixed fallback'
            checks += 1
        # The complete before/after sigdb_check separately covers every existing feature on every build. The negative
        # cases use the newest server and client (both fully resolve these anchors; the client composes its own
        # lock/respec/build overlays): a lost capture must not silently stop unrelated features.
        if exe.parent.name in ('server-27094742', 'client-27093864'):
            for probe, (constant, allowed) in LOCAL.items():
                changed = copy.deepcopy(doc)
                changed['symbols'][probe]['find'] = [{'pattern': 'DE AD BE EF 11 22 33 44 55 66 77 88'}]
                _, lost, after = Resolver(image, changed).run()
                assert not lost.get(constant, {}).get('ok'), f'lost {probe} must leave {constant} unresolved'
                changed_features = {n for n, v in features.items() if after[n] != v}
                assert changed_features == allowed, f'lost {probe}: features held {sorted(changed_features)}, expected exactly {sorted(allowed)}'
                assert after['items.transaction'] == features['items.transaction'], f'{probe} must not gate items.transaction'
                assert after['items.move'] == features['items.move'], f'{probe} must not gate moves'
                checks += 4
        print(f'PASS {exe.parent.name}: {len(EXPECTED)} historical station/recipe values unchanged', flush=True)
    print(f'station layout sigdb: {checks} checks passed across {len(args.exe)} static exes')


if __name__ == '__main__':
    main()
