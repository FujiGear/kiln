#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Map identity declaration/gating checks only; real-executable qualification runs on the merged branch."""
import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[4]


class IdentityContract(unittest.TestCase):
    def test_client_only_and_explicit_field(self):
        d = json.loads((ROOT / 'sigdb/symbols/client.d/markers-map-identity.json').read_text())
        self.assertEqual(d['side'], 'client')
        self.assertEqual(d['constants']['markers/entry.entity']['value'], 0)
        f = d['features']['markers.game_identity']
        self.assertEqual(set(f['constants']), {'markers/entry.entity', 'markers/entry.size'})
        self.assertEqual(set(f['symbols']), {'@markers/Entry', '@markers/EntryStride', '@markers/EntryType'})

    def test_only_previously_measured_entry_builds(self):
        d = json.loads((ROOT / 'sigdb/symbols/client.d/markers-map-identity.json').read_text())
        old = json.loads((ROOT / 'sigdb/symbols/client.d/map-native.json').read_text())
        q = d['features']['markers.game_identity']['qualification']
        measured = old['features']['markers.game_visibility']['qualification']['builds']
        self.assertEqual(q['side'], 'client')
        self.assertEqual(q['level'], 'static')
        self.assertEqual({(b['exe_sha256'], b['steam_build']) for b in q['builds']},
                         {(b['exe_sha256'], b['steam_build']) for b in measured})
        for b in q['builds']:
            self.assertEqual(b['constants'], {'markers/entry.entity': 0, 'markers/entry.size': 160})

    def test_service_requires_qualified_identity_and_optional_name(self):
        source = (ROOT / 'native/services/markers/surfaces.cpp').read_text()
        self.assertIn('qualified/markers.game_identity', source)
        self.assertIn('constant("markers/entry.entity", &entity)', source)
        self.assertIn('g_layout.entity = g_game_identity ? entity : -1', source)
        self.assertIn('qualified/map.hover', source)
        self.assertIn('constant("map/entry.loca", &name_loca)', source)
        self.assertIn('!g_game_on || !g_game_identity', source)

    def test_old_rows_unchanged_new_slot_at_tail(self):
        header = (ROOT / 'native/core/abi/services/kiln_markers_map.h').read_text()
        self.assertLess(header.index('KILN_CALL* game_rows)'), header.index('KILN_CALL* game_rows_detail)'))
        self.assertIn('sizeof(KilnMarkerGameRow) == 48', header)
        self.assertIn('offsetof(KilnMarkersMapApi, game_rows_detail) == 32', header)


if __name__ == '__main__':
    unittest.main()
