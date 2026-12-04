#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Literal parity and exact lost-probe scope on the seven static game images. Never executes them."""
import copy
import hashlib
import json
from pathlib import Path
import sys
import unittest
sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
from peimg import Image
from sides import merged, compose
from sigdb_check import Resolver

OLD = {
    'ui/ammo.catalog_registry': 0x50, 'ui/ammo.catalog_map': 0x38,
    'ui/ammo.catalog_capacity': 0x10, 'ui/ammo.catalog_count': 0x54,
    'ui/ammo.catalog_bits': 8, 'ui/ammo.catalog_keys': 0x28,
    'ui/ammo.catalog_values': 0x40, 'ui/ammo.catalog_category': 0xcc,
    'ui/ammo.catalog_subtype': 0xcd, 'ui/ammo.held_info': 0x78,
    'ui/ammo.catalog_category_base': 6, 'ui/ammo.catalog_category_delta': 2,
    'ui/ammo.catalog_subtype_first': 1, 'ui/ammo.catalog_subtype_delta': 1,
}
READERS = {'ui.ammo.catalog', 'ui.ammo.context'}
def owners(name):
    return {'ui.ammo.context' if name in ('@ui/AmmoHeldInfo', 'ui/ammo.held_info') else 'ui.ammo.catalog'}
PROBES = ('@ui/AmmoCatalogAccess', '@ui/AmmoCatalogMap', '@ui/AmmoHeldInfo')
BUILDS = {'client': (26430625,27054636,27063612,27093864), 'server': (26430253,27054986,27094742)}

class CatalogParity(unittest.TestCase):
    def test_reader_feature_dependencies(self):
        doc = merged(ROOT / 'sigdb/symbols/client.json')
        for name in OLD:
            readers = {n for n,f in doc['features'].items() if name in f.get('constants', [])}
            self.assertEqual(readers, owners(name), name)
        for name in PROBES:
            readers = {n for n,f in doc['features'].items() if name in f.get('symbols', [])}
            self.assertEqual(readers, owners(name), name)

    def test_values_and_exact_loss_scope(self):
        rows = ['side\tbuild\tsha256\tvalue\told\tnew\tfeatures_changed']
        for side, builds in BUILDS.items():
            doc = merged(ROOT / f'sigdb/symbols/{side}.json')
            # Resolver ignores descriptor-only definitions; the real offline checker does the same.
            doc['symbols'] = {k:v for k,v in doc['symbols'].items() if 'find' in v}
            for build in builds:
                with self.subTest(side=side, build=build):
                    exe = self.binaries / f'{side}-{build}' / ('enshrouded.exe' if side=='client' else 'enshrouded_server.exe')
                    sha = hashlib.sha256(exe.read_bytes()).hexdigest()
                    image = Image(exe)
                    symbols, constants, features = Resolver(image, doc).run()
                    baseline = json.loads((ROOT / f'sigdb/builds/{side}/{sha}.json').read_text())
                    types = {t['qualifiedName']:t for t in json.loads((ROOT / f'sigdb/types/{side}/{sha}.json').read_text())['types']}
                    setup = types['keen::ecs::InventorySetup']
                    self.assertEqual(setup['size'], 84)
                    categories = {v['name']:v['value'] for v in types['keen::InventoryCategory']['values']}
                    self.assertEqual((categories['Generic'],categories['Virtual']),(4,5))
                    self.assertEqual({f['name']:f['offset'] for f in setup['fields']}, {
                        'linksEntities':0, 'linksCategories':64, 'inventoryFlags':80,
                        'genericSlotCount':81, 'availableSlotCount':82, 'isInitialized':83})
                    slot = types['keen::ecs::SlotSelection']
                    field = next(f for f in slot['fields'] if f['name']=='actionbarSlotSelection')
                    self.assertEqual(field['offset'], 0xc0)
                    self.assertEqual(types[field['type']]['size'], 1)
                    index = next(f for f in types[field['type']]['fields'] if f['name']=='index')
                    self.assertEqual(index['offset'], 0)
                    self.assertEqual(types[index['type']]['size'], 1)
                    rows += [f'{side}\t{build}\t{sha}\ttypes/InventorySetup.size\t0x54\t0x54\t0',
                             f'{side}\t{build}\t{sha}\ttypes/SlotSelection.actionbarSlotSelection\t0xc0\t0xc0\t0']
                    # Records are the pre-move feature baseline; refresh must not change a feature's state.
                    self.assertEqual({n:v for n,v in features.items() if n not in READERS},
                                     {n:v for n,v in baseline['features'].items() if n not in READERS})
                    if side == 'server':
                        self.assertFalse(set(OLD) & constants.keys())
                        for name, value in OLD.items():
                            rows.append(f'{side}\t{build}\t{sha}\t{name}\t{value:#x}\tn/a (client reader)\t0')
                        continue
                    for name, value in OLD.items():
                        self.assertTrue(name in constants, name)
                        self.assertTrue(constants[name]['ok'], name)
                        self.assertEqual(constants[name]['value'], value, name)
                        self.assertNotIn('value', doc['constants'][name], 'must be captured, not fixed data')
                        readers = {n for n,f in doc['features'].items() if name in f.get('constants', [])}
                        self.assertEqual(readers, owners(name), name)
                        rows.append(f'{side}\t{build}\t{sha}\t{name}\t{value:#x}\t{value:#x}\t0')
                    focused = next(d for n,d,_ in compose(side) if n == 'tools-presentation.json')
                    _, _, focused_features = Resolver(image, focused).run()
                    for probe in PROBES:
                        readers = {n for n,f in doc['features'].items() if probe in f.get('symbols', [])}
                        self.assertEqual(readers, owners(probe), probe)
                        # Restrict mutation replays to this service: other features cannot cite these private probes.
                        lost = copy.deepcopy(focused)
                        lost['symbols'][probe]['find'][0]['pattern'] = '0F 0B ' * 32
                        _, _, held = Resolver(image, lost).run()
                        changed = {n for n in held if focused_features[n] != held[n]}
                        self.assertEqual(changed, owners(probe), (build, probe, changed))
        if self.output:
            self.output.write_text('\n'.join(rows)+'\n')

if __name__ == '__main__':
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument('--binaries', type=Path, required=True)
    ap.add_argument('--parity', type=Path)
    args = ap.parse_args()
    CatalogParity.binaries, CatalogParity.output = args.binaries, args.parity
    unittest.main(argv=[sys.argv[0]])
