# SPDX-License-Identifier: MIT
"""Build-specific alternatives and fail-closed partial verification."""
import copy
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import port
from test_sigport import build_pe, h


class BuildSpecificPort(unittest.TestCase):
    def test_new_build_only_strategy_is_not_zero_confidence(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            old, new = root / 'old.exe', root / 'new.exe'
            build_pe(old, [([h('B8 11 22 33 44 C3')], True)])
            build_pe(new, [([h('B8 55 66 77 88 C3')], True)])
            defs = root / 'server.json'
            defs.write_text(json.dumps({'symbols': {'Fn': {'find': [
                {'pattern': 'B8 11 22 33 44 C3'}, {'pattern': 'B8 55 66 77 88 C3'}]}},
                'features': {'feature': {'symbols': ['Fn']}}}))
            out = root / 'out'
            rc = port.main(['--old', str(old), '--new', str(new), '--defs', str(defs),
                            '--out', str(out), '--cache', str(root / 'cache'), '--quiet'])
            report = json.loads((out / 'report.json').read_text())
            self.assertEqual(rc, 0, report['summary'])
            self.assertEqual(report['symbols']['Fn']['confidence'], 1.0)
            self.assertEqual(report['symbols']['Fn']['method'], 'existing')
            self.assertTrue(report['summary']['defs_unchanged'])
            self.assertEqual((out / 'symbols.patch').read_text(), '')
            bad_proof = port.main(['--old', str(old), '--new', str(new), '--defs', str(defs),
                '--out', str(root/'bad-proof'), '--cache', str(root/'cache'), '--quiet',
                '--prove-identical', '--table-bindings', str(root/'missing-bindings.json')])
            self.assertEqual(bad_proof, 2, 'bad proof inputs are not an incomplete-port exit 1')

    def test_existing_new_build_probe_group_scores_every_matching_capture(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            old, new = root/'old.exe', root/'new.exe'
            build_pe(old, [([h('B8 11 22 33 44 C3')], True)])
            build_pe(new, [([h('B8 55 66 77 88 C3')], True)])
            scope = {'symbol': 'Fn', 'size': 6}
            defs = root/'server.json'
            defs.write_text(json.dumps({'symbols': {
                'Fn': {'find': [{'pattern': 'B8 ?? ?? ?? ?? C3'}]},
                '@mixed': {'find': [{'scope': scope, 'pattern': 'B8 {value:d32} C3'},
                                   {'scope': scope, 'pattern': '55 66 77 88 C3'}]},
                '@new_only': {'find': [{'scope': scope, 'pattern': 'B8 55 66 77 88 C3'}]}},
                'constants': {'value': {}},
                'features': {'feature': {'symbols': ['Fn', '@mixed', '@new_only'], 'constants': ['value']}}}))
            out = root/'out'
            rc = port.main(['--old', str(old), '--new', str(new), '--defs', str(defs), '--out', str(out),
                            '--cache', str(root/'cache'), '--quiet'])
            r = json.loads((out/'report.json').read_text())
            self.assertEqual(rc, 0, r['summary'])
            # The member with an old site is judged by the matcher (an exact match inside the paired function), the
            # new-build-only member counts as existing; the group scores its weakest member.
            mixed = {s['tag']: s for s in r['symbols']['@mixed']['strategies']}
            self.assertEqual(mixed['@mixed.find[0]']['method'], 'exact')
            self.assertEqual(mixed['@mixed.find[1]']['method'], 'existing')
            self.assertEqual(r['symbols']['@mixed']['confidence'], 0.99)
            self.assertEqual(r['symbols']['@new_only']['confidence'], 1.0)
            self.assertEqual(r['constants']['value']['confidence'], 0.99)
            self.assertEqual(r['summary']['partial']['holds'], [])
            self.assertTrue(r['summary']['defs_unchanged'])

    def test_probe_member_with_an_old_site_keeps_the_matchers_doubt(self):
        # A new-build-only member must not turn the group's old-site members into confident existing matches: an
        # exact match the matcher cannot confirm (outside the function the old site maps to) stays a hold.
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            old, new = root/'old.exe', root/'new.exe'
            build_pe(old, [([h('B8 11 22 33 44 C3')], True)])
            build_pe(new, [([h('B8 55 66 77 88 C3')], True)])
            scope = {'symbol': 'Fn', 'size': 6}
            defs = root/'server.json'
            defs.write_text(json.dumps({'symbols': {
                'Fn': {'find': [{'pattern': 'B8 ?? ?? ?? ?? C3'}]},
                '@mixed': {'find': [{'scope': scope, 'pattern': 'B8 {value:d32} C3'},
                                   {'scope': scope, 'pattern': '55 66 77 88 C3'}]}},
                'constants': {'value': {}},
                'features': {'feature': {'symbols': ['Fn', '@mixed'], 'constants': ['value']},
                             'other': {'symbols': ['Fn']}}}))
            located = []
            real = port.Porter.locate

            def unconfirmed(porter, s):
                found = real(porter, s)
                if found and s.tag == '@mixed.find[0]':
                    located.append(s.tag)
                    s.method, s.conf = 'exact-unconfirmed', 0.5
                return found
            out = root/'out'
            try:
                port.Porter.locate = unconfirmed
                rc = port.main(['--old', str(old), '--new', str(new), '--defs', str(defs), '--out', str(out),
                                '--cache', str(root/'cache'), '--quiet'])
            finally:
                port.Porter.locate = real
            r = json.loads((out/'report.json').read_text())
            self.assertEqual(located, ['@mixed.find[0]'], 'the old-site member went through the matcher')
            self.assertEqual(r['symbols']['@mixed']['confidence'], 0.5)
            self.assertEqual(rc, 1)
            self.assertEqual([h['feature'] for h in r['summary']['partial']['holds']], ['feature'])
            self.assertTrue(r['summary']['partial']['markable'])

    def test_incomplete_candidate_contains_the_reported_holds(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            old, new = root/'old.exe', root/'new.exe'
            build_pe(old, [([h('B8 11 22 33 44 C3')], True)])
            build_pe(new, [([h('B8 11 22 33 44 C3')], True)])
            defs = root/'server.json'
            defs.write_text(json.dumps({'symbols': {'Fn': {'find': [{'pattern': 'B8 11 22 33 44 C3'}]}},
                                        'features': {'feature': {'symbols': ['Fn']}}}))
            (root/'server.d').mkdir()
            (root/'server.d/typed.json').write_text(json.dumps({'format': 1, 'symbols': {},
                'sigs': {'Fn': {'ret': 'u32', 'args': [], 'invoke': 'any'}}}))
            out = root/'out'
            rc = port.main(['--old', str(old), '--new', str(new), '--defs', str(defs), '--out', str(out),
                            '--cache', str(root/'cache'), '--min-confidence', '1.01', '--quiet'])
            report = json.loads((out/'report.json').read_text())
            record = json.loads(next((out/'builds/server').glob('*.json')).read_text())
            self.assertEqual(rc, 1)
            self.assertFalse(report['summary']['complete'])
            self.assertTrue(report['summary']['partial']['markable'])
            self.assertEqual(record['holds'], report['summary']['partial']['holds'])
            self.assertEqual({h['feature'] for h in record['holds']}, {'feature', 'sig/Fn'})
            self.assertFalse(record['verified'])


class PartialMark(unittest.TestCase):
    def setUp(self):
        self.doc = {'symbols': {'Fn': {'find': [{'pattern': 'C3'}]}},
                    'features': {'a': {'symbols': ['Fn']}, 'b': {'requires': ['a']},
                                 'c': {'constants': ['size']}, 'd': {'symbols': ['Good']}}}
        self.syms = {'Fn': {'ok_old': True, 'ok_new': True, 'confidence': 0.5},
                     'Good': {'ok_old': True, 'ok_new': True, 'confidence': 1.0}}
        self.consts = {'size': {'ok_old': True, 'ok_new': False, 'confidence': 0.0}}

    def test_low_names_hold_direct_and_transitive_features(self):
        plan = port.partial_plan(self.doc, self.syms, self.consts, 0.8, [], [])
        self.assertTrue(plan['markable'])
        self.assertEqual({h['feature'] for h in plan['holds']}, {'a', 'b', 'c'})
        self.assertTrue(all(h['reason'] for h in plan['holds']))
        self.assertEqual(plan['uncovered'], [])

    def test_uncovered_name_cannot_be_marked(self):
        self.syms['Orphan'] = {'ok_old': True, 'ok_new': False, 'confidence': 0.0}
        plan = port.partial_plan(self.doc, self.syms, self.consts, 0.8, [], [])
        self.assertFalse(plan['markable'])
        self.assertIn('symbols:Orphan', plan['uncovered'])

    def test_must_port_and_written_tree_mismatch_still_block(self):
        for failed, mismatches in [(['must-port Fn'], []), ([], ['Fn'])]:
            with self.subTest(failed=failed, mismatches=mismatches):
                plan = port.partial_plan(self.doc, self.syms, self.consts, 0.8, failed, mismatches)
                self.assertFalse(plan['markable'])

    def test_changed_probe_holds_its_feature(self):
        self.doc['features']['a']['symbols'] = ['@probe']
        self.syms['@probe'] = {'ok_old': True, 'ok_new': False, 'confidence': 0.0}
        del self.syms['Fn']
        plan = port.partial_plan(self.doc, self.syms, self.consts, 0.8, [], [])
        self.assertTrue(plan['markable'])
        self.assertIn('a', {h['feature'] for h in plan['holds']})

    def test_scope_and_capture_consumers_are_held_too(self):
        self.doc['symbols']['Probe'] = {'find': [{'scope': {'symbol': 'Fn', 'size': 16},
                                                   'pattern': 'B8 {size:d32}'}]}
        self.doc['features']['scope_consumer'] = {'symbols': ['Probe']}
        self.syms['Probe'] = {'ok_old': True, 'ok_new': True, 'confidence': 1.0}
        self.consts['size'] = {'ok_old': True, 'ok_new': True, 'confidence': 1.0}
        plan = port.partial_plan(self.doc, self.syms, self.consts, 0.8, [], [])
        self.assertEqual({h['feature'] for h in plan['holds']}, {'a', 'b', 'c', 'scope_consumer'})

    def test_plan_does_not_mutate_input(self):
        before = copy.deepcopy((self.doc, self.syms, self.consts))
        port.partial_plan(self.doc, self.syms, self.consts, 0.8, [], [])
        self.assertEqual(before, (self.doc, self.syms, self.consts))


if __name__ == '__main__':
    unittest.main()
