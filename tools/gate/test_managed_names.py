#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The managed enum boundary keeps public ids stable, with per-build names as its only game numbers."""
import json
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
BUILDS = {26430625, 27054636, 27063612, 27093864, 26430253, 27054986, 27094742}
JUMPS = ['Invalid', 'Default', 'DoubleDefault', 'DoubleSprint', 'DoubleMountain', 'Sprint',
         'DefaultSubmerged', 'StruggleSubmerged', 'Glider', 'HookSwingEnter', 'HookSwingDefaultExit',
         'HookSwingSprintExit', 'LadderClimbing', 'FreeClimbing', 'Mountain', 'Slide', 'Attack',
         'Airwolf', 'NpcMovement', 'JumpPad']


class ManagedNames(unittest.TestCase):
    def test_jump_values_equal_the_old_literals_on_all_seven_builds(self):
        seen = set()
        for file in sorted((ROOT / 'sigdb/builds').glob('*/*.json')):
            record = json.loads(file.read_text())
            if record.get('steam_build') not in BUILDS:
                continue
            seen.add(record['steam_build'])
            dump = json.loads((ROOT / 'sigdb/types' / record['side'] / file.name).read_text())
            self.assertEqual(record['sha256'], dump['exe_sha256'])
            types = [t for t in dump['types'] if t['qualifiedName'] == 'keen::actor::JumpType']
            self.assertEqual(1, len(types))
            ty = types[0]
            self.assertEqual((12, 1), (ty['kind'], ty['size']))
            self.assertEqual(dict(zip(JUMPS, range(20))), {v['name']: v['value'] for v in ty['values']})
            self.assertEqual(20, len(ty['values']))
        self.assertEqual(BUILDS, seen)

    def test_public_jump_ids_keep_their_shipped_numbers(self):
        text = (ROOT / 'managed/services/Kiln.Players/JumpSelection.cs').read_text()
        body = text.split('public enum JumpType : byte', 1)[1].split('\n}', 1)[0]
        self.assertEqual(list(zip(JUMPS, map(str, range(20)))), re.findall(r'^    (\w+) = (\d+),', body, re.M))

    def test_only_the_managed_jump_row_consumes_the_names(self):
        uses = {}
        for file in (ROOT / 'sigdb/capabilities').glob('*.json'):
            doc = json.loads(file.read_text())
            for name, row in doc.get('capabilities', {}).items():
                names = [n for n in row.get('inputs', {}).get('enums', []) if n.startswith('keen::actor::JumpType.')]
                if names:
                    uses[name] = names
        self.assertEqual({'players.jump_selection': ['keen::actor::JumpType.' + n for n in JUMPS]}, uses)


if __name__ == '__main__':
    unittest.main()
