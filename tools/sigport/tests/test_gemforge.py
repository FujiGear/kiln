# SPDX-License-Identifier: MIT
"""Read-only signature and relationship regression on the measured client (never executes it)."""
import copy
import hashlib
import json
import os
import struct
import subprocess
import sys
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from sigdb_check import Resolver, parse
from sides import merged
from peimg import Image

EXE = os.environ.get('KILN_GEMFORGE_EXE')
ROOT = Path(__file__).resolve().parents[3]
# The measured clients: where ui.gemforge.inspect's sites are and the layout values sigdb measures there (client
# 27054636 since 0.2.0-dev.32.7: the play data's local entity moved from +0x18 to +0x20, the rest is unchanged).
BUILDS = {
    '5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77': {  # client 26430625
        'rvas': {'GemForgeMenu': 0xcacb20, 'GemForgeLists': 0xcafac0, 'GemForgeCandidates': 0xd27cb0,
                 'GemForgeGrid': 0xcaefc0, 'GemForgeSourceRet': 0xcafbac, 'GemForgeSlotRet': 0xcaf59a,
                 'GemForgeScreenCall': 0xc61196, 'GemForgeListsCall': 0xcae1f4, 'GemForgeGemsCall': 0xcaff97,
                 'GemForgeWeaponsCall': 0xcaffd3, 'GemForgeEnd': 0xcaeece},
        'local': 0x18},
    '9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c': {  # client 27054636
        'rvas': {'GemForgeMenu': 0xcc4d00, 'GemForgeLists': 0xcc7d70, 'GemForgeCandidates': 0xd3fff0,
                 'GemForgeGrid': 0xcc7270, 'GemForgeSourceRet': 0xcc7e5c, 'GemForgeSlotRet': 0xcc784a,
                 'GemForgeScreenCall': 0xc714a6, 'GemForgeListsCall': 0xcc64ca, 'GemForgeGemsCall': 0xcc8247,
                 'GemForgeWeaponsCall': 0xcc8283, 'GemForgeEnd': 0xcc7195},
        'local': 0x20},
}

@unittest.skipUnless(EXE, 'set KILN_GEMFORGE_EXE to a measured client file (26430625 or 27054636)')
class GemForgeSignatures(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.sha = hashlib.sha256(Path(EXE).read_bytes()).hexdigest()
        if cls.sha not in BUILDS:
            raise unittest.SkipTest(f'{EXE} is no measured client')
        cls.build = BUILDS[cls.sha]
        cls.image = Image(EXE)
        cls.doc = merged(ROOT / 'sigdb/symbols/client.json')
        cls.resolved = Resolver(cls.image, cls.doc).run()

    def resolve(self, doc):
        return Resolver(self.image, doc).run()

    def test_measured_unique_symbols_and_relationships(self):
        symbols, constants, features = self.resolved
        self.assertTrue(features.get('ui.gemforge.inspect'))
        resolver = Resolver(self.image, self.doc)
        definitions = json.loads((ROOT / 'sigdb/symbols/client.d/gemforge.json').read_text())
        needed = set(definitions['features']['ui.gemforge.inspect']['symbols'])
        for name, definition in definitions['symbols'].items():
            if name not in needed:
                continue  # ui.gemforge.sources' sites: their own feature (off on 27054636)
            for strategy in definition['find']:
                lo, hi = resolver.text_lo, resolver.text_hi
                if 'scope' in strategy:
                    lo = symbols[strategy['scope']['symbol']]['rva']
                    hi = min(hi, lo + strategy['scope']['size'])
                self.assertEqual(1, len(resolver.scan(parse(strategy['pattern'])[0], lo, hi)), name)
        for name, rva in self.build['rvas'].items():
            self.assertEqual(rva, symbols['ui/' + name]['rva'], name)
        for name, value in {'ui/gemforge.sockets': 0x6b40, 'ui/gemforge.socketCount': 0x6b48,
                            'ui/gemforge.selected': 0x10, 'ui/gemforge.weapon': 0x18, 'ui/gemforge.arrayCount': 8,
                            'ui/play.localEntity': self.build['local'], 'ui/play.models': 0x3060,
                            'ui/play.modelsCount': 0x3068, 'ui/model.stride': 0x8f70}.items():
            self.assertEqual(value, constants[name]['value'], name)
            if name != 'ui/model.stride':
                self.assertIn('captures', constants[name]['source'], name)  # the build's own, not a fixed number

    def test_hash_screen_switch_and_all_direct_call_edges(self):
        self.assertIn(self.sha, BUILDS)
        symbols, constants, _ = self.resolved
        def at(name): return symbols['ui/' + name]['rva']
        index = self.image.img[constants['ui/gemforge.switchMap']['value'] + 45 - 22]
        self.assertEqual(4, index)
        target = struct.unpack_from('<I', self.image.img, constants['ui/gemforge.switchTargets']['value'] + index * 4)[0]
        self.assertEqual(at('GemForgeScreenCall'), target)
        for site, callee, back in [('GemForgeScreenCall', 'GemForgeMenu', 0), ('GemForgeListsCall', 'GemForgeLists', 0),
                                   ('GemForgeGemsCall', 'GemForgeGrid', 0), ('GemForgeWeaponsCall', 'GemForgeGrid', 0),
                                   ('GemForgeSourceRet', 'GemForgeCandidates', 5), ('GemForgeSlotRet', 'ItemSlot', 5)]:
            address = at(site) - back
            self.assertEqual(0xe8, self.image.img[address])
            self.assertEqual(at(callee), address + 5 + struct.unpack_from('<i', self.image.img, address + 1)[0], site)

    @unittest.skipUnless(os.environ.get('KILN_FPTOOL'), 'set KILN_FPTOOL to verify the core ABI fingerprint')
    def test_core_fingerprint_matches_raw_hook_guard(self):
        request = Path(os.environ['KILN_GEMFORGE_SCRATCH']) / 'gemforge-fp-request.json'
        grid = self.build['rvas']['GemForgeGrid']
        request.write_text(json.dumps({'rvas': [grid]}))
        result = json.loads(subprocess.check_output([os.environ['KILN_FPTOOL'], EXE, str(request)], text=True))
        fp = result['rvas'][hex(grid)]
        self.assertEqual('ok', fp['result'])
        self.assertEqual(['rcx', 'rdx', 'r8', 'r9'], fp['reads'])
        self.assertEqual(['xmm0', 'xmm2', 'xmm3'], fp['passes'])
        self.assertEqual(['0x30'], fp['stack'])
        self.assertEqual([], fp['indirect'])
        self.assertEqual('rax', fp['ret'])
        self.assertEqual(300, fp['insns'])
        self.assertTrue(fp['truncated'])

    def test_conflicting_call_edge_disables_feature(self):
        doc = copy.deepcopy(self.doc)
        edge = doc['symbols']['ui/GemForgeSourceRet']['find'][0]
        edge['pattern'] = edge['pattern'].replace('ui/GemForgeCandidates:rel32', 'ui/GemForgeMenu:rel32')
        _, _, features = self.resolve(doc)
        self.assertFalse(features.get('ui.gemforge.inspect'))

    def test_conflicting_layout_capture_disables_feature(self):
        doc = copy.deepcopy(self.doc)
        doc['constants']['ui/gemforge.sockets']['value'] = 0x6b50
        _, _, features = self.resolve(doc)
        self.assertFalse(features.get('ui.gemforge.inspect'))

if __name__ == '__main__':
    unittest.main()
