# SPDX-License-Identifier: MIT
import copy
import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import qualify
from exeinfo import sha256
from test_sigport import build_pe, h


class QualificationStage(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.d = Path(self.tmp.name)
        self.old, self.new = self.d/'old.exe', self.d/'new.exe'
        build_pe(self.old, [([h('b8 01 00 00 00 c3')], True)])
        build_pe(self.new, [([h('90 c3')], True), ([h('b8 01 00 00 00 c3')], True)])
        self.osha, self.nsha = sha256(self.old), sha256(self.new)
        self.doc = {'symbols': {'Fn': {'find': [{'pattern': 'B8 {literal:d32} C3'}]}},
                    'constants': {'literal': {}}, 'features': {'feature': {'symbols': ['Fn'],
                    'qualification': {'builds': [{'exe_sha256': self.osha, 'constants': {'literal': 1}}]}}}}
        self.defs = self.d/'server.json'
        self.report = {'side': 'server', 'old': {'exe': str(self.old), 'sha256': self.osha},
                       'new': {'exe': str(self.new), 'sha256': self.nsha}}

    def tearDown(self):
        self.tmp.cleanup()

    def run_stage(self, **opts):
        self.defs.write_text(json.dumps(self.doc))
        caps = self.d/'caps'
        caps.mkdir(exist_ok=True)
        (caps/'api.cpp').write_text('const char* q = "qualified/feature";')
        roots = opts.pop('capability_roots', [caps])
        return qualify.run(self.report, self.defs, None, self.d/'out', 2, date='2026-12-03',
                           capability_roots=roots, **opts)

    def test_constant_pins_are_dependencies_even_when_not_listed_on_feature(self):
        proof, record, _ = self.run_stage()
        self.assertIn('feature', record['qualified'], record['holds'])
        self.assertEqual(proof['features']['feature']['constants'], {'literal': 1})
        legacy = json.loads((self.d/'out/qualifications.legacy.json').read_text())
        self.assertEqual(legacy['feature']['constants'], {'literal': 1})
        self.assertEqual(legacy['feature']['exe_sha256'], self.nsha)
        self.assertEqual(record['qualified']['feature']['level'], 'static')

    def test_record_writer_uses_the_build_record_qualify_contract(self):
        self.doc['features']['feature']['constants'] = ['literal']
        _, fragment, _ = self.run_stage()
        path = self.d/'out/builds/server'/f'{self.nsha}.json'
        self.assertTrue(path.is_file(), 'record writer must call build_record.py qualify, not just emit a fragment')
        record = json.loads(path.read_text())
        self.assertEqual(record['qualified'], fragment['qualified'])
        self.assertFalse(record['verified'])
        self.assertEqual(record['record'], 2)

    def test_unasked_record_name_uses_legacy_adapter_without_bypassing_validation(self):
        caps = self.d/'unasked'
        caps.mkdir()
        (caps/'api.cpp').write_text('/* core uses a legacy definition qualification, not qualified/feature */')
        _, rec, _ = self.run_stage(capability_roots=[caps])
        self.assertNotIn('feature', rec['qualified'])
        legacy = json.loads((self.d/'out/qualifications.legacy.json').read_text())
        self.assertIn('feature', legacy)
        written = json.loads((self.d/'out/builds/server'/f'{self.nsha}.json').read_text())
        self.assertNotIn('feature', written.get('qualified', {}))

    def test_qualification_writer_keeps_the_ports_explicit_holds(self):
        self.report['summary'] = {'partial': {'holds': [{'feature': 'feature', 'reason': 'port fixture hold'}]}}
        _, record, _ = self.run_stage()
        self.assertEqual(record['qualified'], {})
        self.assertIn({'feature': 'feature', 'reason': 'port fixture hold'}, record['holds'])
        legacy = json.loads((self.d/'out/qualifications.legacy.json').read_text())
        self.assertEqual(legacy, {})
        self.report['summary']['partial']['holds'] = [{'feature': 'missing', 'reason': 'bad fixture'}]
        with self.assertRaisesRegex(ValueError, 'invalid port holds'):
            self.run_stage()

    def test_source_record_hold_is_not_cleared_by_identical_code(self):
        self.doc['features']['dependency'] = {'symbols': ['Fn']}
        self.doc['features']['feature']['requires'] = ['dependency']
        source = self.d/'source.json'
        for kind, name in [('feature', 'feature'), ('feature', 'dependency'), ('capability', 'qualified/feature')]:
            with self.subTest(kind=kind, name=name):
                source.write_text(json.dumps({'sha256': self.osha, 'side': 'server', 'verified': True,
                    'holds': [{kind: name, 'reason': 'source contract remains unproven'}]}))
                _, record, _ = self.run_stage(old_record=source)
                self.assertEqual(record['qualified'], {})
                self.assertIn('source contract remains unproven', record['holds'][0]['reason'])
                legacy = json.loads((self.d/'out/qualifications.legacy.json').read_text())
                self.assertEqual(legacy, {})
        self.doc['features']['feature'].pop('requires')
        source.write_text(json.dumps({'sha256': self.osha, 'side': 'server', 'verified': True,
            'holds': [{'feature': 'dependency', 'reason': 'unrelated feature stays held'}]}))
        _, record, _ = self.run_stage(old_record=source)
        self.assertIn('feature', record['qualified'], 'an unrelated source hold must not infect this feature')
        source.write_text(json.dumps({'sha256': self.osha, 'side': 'server', 'verified': True,
            'holds': [{'feature': 'missing', 'reason': 'invalid source feature'}]}))
        with self.assertRaisesRegex(ValueError, 'invalid source holds'):
            self.run_stage(old_record=source)

    def test_literal_change_holds_not_qualifies(self):
        build_pe(self.new, [([h('b8 02 00 00 00 c3')], True)])
        self.report['new']['sha256'] = sha256(self.new)
        proof, record, _ = self.run_stage()
        self.assertEqual(record['qualified'], {})
        self.assertIn('Not identical', record['holds'][0]['reason'])
        self.assertFalse(proof['features']['feature']['identical'])

    def test_leaf_bounds_come_from_reachable_calls_not_cached_ranges(self):
        # Neither leaf has .pdata. Its entry is a direct call from an authoritative .pdata function.
        build_pe(self.old, [([h('48 83 ec 28'), ('call', 1), h('48 83 c4 28 c3')], True),
                            ([h('b8 01 00 00 00 c3')], False)])
        build_pe(self.new, [([h('90 c3')], True),
                            ([h('48 83 ec 28'), ('call', 2), h('48 83 c4 28 c3')], True),
                            ([h('b8 01 00 00 00 c3')], False)])
        self.osha, self.nsha = sha256(self.old), sha256(self.new)
        self.report['old']['sha256'], self.report['new']['sha256'] = self.osha, self.nsha
        self.doc['features']['feature']['qualification']['builds'][0]['exe_sha256'] = self.osha
        _, rec, _ = self.run_stage()
        self.assertIn('feature', rec['qualified'], rec['holds'])

    def test_callee_mapping_is_established_by_raw_callsite_and_callee_proof(self):
        build_pe(self.old, [([h('48 83 ec 28'), ('call', 1), h('48 83 c4 28 c3')], True),
                            ([h('b8 01 00 00 00 c3')], True)])
        build_pe(self.new, [([h('90 c3')], True),
                            ([h('48 83 ec 28'), ('call', 2), h('48 83 c4 28 c3')], True),
                            ([h('b8 01 00 00 00 c3')], True)])
        self.osha, self.nsha = sha256(self.old), sha256(self.new)
        self.report['old']['sha256'], self.report['new']['sha256'] = self.osha, self.nsha
        self.doc['symbols']['Fn']['find'][0]['pattern'] = '48 83 EC 28 E8 ?? ?? ?? ?? 48 83 C4 28 C3'
        self.doc['constants'] = {}
        self.doc['features']['feature']['qualification']['builds'] = [{'exe_sha256': self.osha}]
        _, rec, _ = self.run_stage()
        self.assertIn('feature', rec['qualified'], rec['holds'])
        # A changed callee is not a relocation, even when the caller and its call-site shape are unchanged.
        build_pe(self.new, [([h('90 c3')], True),
                            ([h('48 83 ec 28'), ('call', 2), h('48 83 c4 28 c3')], True),
                            ([h('b8 02 00 00 00 c3')], True)])
        self.report['new']['sha256'] = sha256(self.new)
        source = self.d/'source.json'
        source.write_text(json.dumps({'sha256': self.osha, 'side': 'server', 'verified': True, 'steam_build': 1}))
        test = self.d/'pins.py'
        test.write_text(f"FEATURE='feature'\nSITES=['Fn']\nKNOWN={{{self.osha!r}: ('server 1',(0x1000,))}}\n")
        specs = {'tables': {str(test): {'KNOWN': {'kind': 'sites', 'symbols': 'SITES'}}}}
        _, rec, tables = self.run_stage(old_record=source, tests=[test], table_bindings=specs)
        self.assertEqual(rec['qualified'], {})
        self.assertEqual(tables[0]['status'], 'proven')
        self.assertEqual(tables[0]['scope'], 'symbol-pins')
        self.assertEqual(tables[0]['value'], ('server 2', (0x1020,)))

    def test_later_callsite_conflict_invalidates_an_earlier_feature(self):
        def caller(tag, target):
            return [h('b9')+tag, h('48 83 ec 28'), ('call', target), h('48 83 c4 28 c3')]
        a, b = bytes.fromhex('11 22 33 44'), bytes.fromhex('55 66 77 88')
        leaf = [h('b8 01 00 00 00 c3')]
        build_pe(self.old, [(caller(a, 2), True), (caller(b, 2), True), (leaf, True)])
        build_pe(self.new, [([h('90 c3')], True), (caller(a, 3), True), (caller(b, 4), True),
                            (leaf, True), (leaf, True)])
        self.osha, self.nsha = sha256(self.old), sha256(self.new)
        self.report['old']['sha256'], self.report['new']['sha256'] = self.osha, self.nsha
        self.doc['symbols'] = {name: {'find': [{'pattern': 'B9 '+tag+' 48 83 EC 28 E8 ?? ?? ?? ?? 48 83 C4 28 C3'}]}
                               for name, tag in [('Fn', '11 22 33 44'), ('FnB', '55 66 77 88')]}
        self.doc['constants'] = {}
        self.doc['features'] = {name: {'symbols': [sym], 'qualification': {'builds': [{'exe_sha256': self.osha}]}}
                                for name, sym in [('feature', 'Fn'), ('other', 'FnB')]}
        test = self.d/'conflicting-pins.py'
        test.write_text(f"FEATURE='feature'\nSITES=['Fn']\nKNOWN={{{self.osha!r}: ('server 1',(0x1000,))}}\n")
        specs = {'tables': {str(test): {'KNOWN': {'kind': 'sites', 'symbols': 'SITES'}}}}
        _, rec, tables = self.run_stage(tests=[test], table_bindings=specs)
        self.assertEqual(rec['qualified'], {})
        self.assertEqual({h['feature'] for h in rec['holds']}, {'feature', 'other'})
        self.assertEqual(tables[0]['status'], 'held')

    def test_no_source_qualification_no_claim(self):
        self.doc['features']['feature']['qualification']['builds'] = []
        _, record, _ = self.run_stage()
        self.assertEqual(record['qualified'], {})
        self.assertIn('no qualification to carry', record['holds'][0]['reason'])

    def test_malformed_sibling_invalidates_the_legacy_qualification_like_runtime(self):
        self.doc['features']['feature']['qualification']['builds'].append({'exe_sha256': 'bad'})
        _, record, _ = self.run_stage()
        self.assertEqual(record['qualified'], {})
        self.assertIn('no qualification to carry', record['holds'][0]['reason'])

    def test_report_identity_must_match_bytes(self):
        self.report['new']['sha256'] = '0'*64
        with self.assertRaisesRegex(ValueError, 'SHA mismatch'):
            self.run_stage()
        self.assertFalse((self.d/'out/qualifications.record.json').exists())

    def test_dependency_cycles_are_held(self):
        self.doc['features']['feature']['requires'] = ['feature']
        _, record, _ = self.run_stage()
        self.assertEqual(record['qualified'], {})
        self.assertTrue(record['holds'])

    def test_test_table_writer_relocates_rvas_without_executing_test_code(self):
        self.doc['features']['feature']['constants'] = ['literal']
        test = self.d/'pins.py'
        test.write_text(f"raise RuntimeError('must not execute')\nFEATURE = 'feature'\nSITES=['Fn']\n"
                        f"KNOWN = {{{self.osha!r}: ('server 1', (0x1000,))}}\n")
        specs = {'tables': {str(test): {'KNOWN': {'kind': 'sites', 'symbols': 'SITES'}}}}
        _, record, tables = self.run_stage(tests=[test], table_bindings=specs)
        self.assertEqual(tables[0]['status'], 'proven', tables)
        self.assertEqual(tables[0]['value'][1], (0x1020,))
        self.assertEqual(tables[0]['key'], self.nsha)

    def test_identity_table_binding_does_not_qualify_changed_code(self):
        build_pe(self.new, [([h('b8 02 00 00 00 c3')], True)])
        self.nsha = sha256(self.new)
        self.report['new']['sha256'] = self.nsha
        rec = self.d/'source.json'
        rec.write_text(json.dumps({'sha256': self.osha, 'side': 'server', 'verified': True, 'steam_build': 1}))
        test = self.d/'identity.py'
        test.write_text(f"FEATURE='feature'\nKNOWN={{{self.osha!r}: 1}}\n")
        specs = {'tables': {str(test): {'KNOWN': {'kind': 'steam-build'}}}}
        _, record, tables = self.run_stage(old_record=rec, tests=[test], table_bindings=specs)
        self.assertEqual(record['qualified'], {})
        self.assertEqual(tables[0]['status'], 'proven')
        self.assertEqual(tables[0]['scope'], 'build-identity')
        self.assertEqual(tables[0]['value'], 2)

    def test_named_pin_must_match_the_old_resolve(self):
        test = self.d/'wrong-pin.py'
        test.write_text(f"FEATURE='feature'\nSITES=['Fn']\nKNOWN={{{self.osha!r}: ('server 1',(0x1001,))}}\n")
        specs = {'tables': {str(test): {'KNOWN': {'kind': 'sites', 'symbols': 'SITES'}}}}
        _, _, tables = self.run_stage(tests=[test], table_bindings=specs)
        self.assertEqual(tables[0]['status'], 'held')
        self.assertIn('disagrees', tables[0]['reason'])

    def test_untyped_image_range_number_is_not_guessed_to_be_an_address(self):
        self.doc['features']['feature']['constants'] = ['literal']
        test = self.d/'ambiguous.py'
        test.write_text(f"FEATURE='feature'\nKNOWN={{{self.osha!r}: ('server 1', (0x1000,))}}\n")
        _, _, tables = self.run_stage(tests=[test])
        self.assertEqual(tables[0]['status'], 'held')
        self.assertIn('explicit', tables[0]['reason'])

    def test_untyped_old_build_number_is_not_carried_to_the_new_key(self):
        # A Steam build number outside the image's sections is no address, but it names the OLD build: copying it
        # unchanged under the new exe's key would be a wrong row. Only an explicit steam-build binding renames it.
        rec = self.d/'source.json'
        rec.write_text(json.dumps({'sha256': self.osha, 'side': 'server', 'verified': True, 'steam_build': 27054636}))
        test = self.d/'builds.py'
        test.write_text(f"FEATURE='feature'\nBUILDS={{{self.osha!r}: dict(steam=27054636, count=3)}}\n")
        _, _, tables = self.run_stage(old_record=rec, tests=[test], table_bindings={'tables': {}})
        self.assertEqual(tables[0]['status'], 'held', tables)
        self.assertNotIn('value', tables[0])
        self.assertIn('steam-build', tables[0]['reason'])
        test.write_text(f"FEATURE='feature'\nBUILDS={{{self.osha!r}: dict(count=3)}}\n")
        _, _, tables = self.run_stage(old_record=rec, tests=[test], table_bindings={'tables': {}})
        self.assertEqual((tables[0]['status'], tables[0]['value']), ('proven', {'count': 3}), tables)

    def test_unmeasurable_operand_text_does_not_become_a_pin(self):
        self.doc['features']['feature']['constants'] = ['literal']
        test = self.d/'pins.py'
        for operand in ('rax, [rip + 0x30]', 'RAX, [RIP + 0X30]', 'rax, [rip + 8]'):
            with self.subTest(operand=operand):
                test.write_text(f"FEATURE='feature'\nKNOWN={{{self.osha!r}: dict(operand={operand!r})}}\n")
                _, _, tables = self.run_stage(tests=[test])
                self.assertEqual(tables[0]['status'], 'held')
                self.assertNotIn('value', tables[0])

    def test_target_definition_pins_cannot_be_bypassed_by_a_record_entry(self):
        self.doc['features']['feature']['qualification']['builds'].append(
            {'exe_sha256': self.nsha, 'constants': {'literal': 2}})
        _, record, _ = self.run_stage()
        self.assertEqual(record['qualified'], {})
        self.assertIn('target definition', record['holds'][0]['reason'])

    def test_duplicate_source_qualifications_refuse_instead_of_last_wins(self):
        rec = self.d/'record.json'
        rec.write_text('{"sha256":'+json.dumps(self.osha)+',"side":"server","verified":true,'
                       '"qualified":{},"qualified":{}}')
        with self.assertRaisesRegex(ValueError, 'duplicate qualification'):
            self.run_stage(old_record=rec)

    def test_invalid_source_level_cannot_grant_a_new_qualification(self):
        self.doc['features']['feature']['qualification']['builds'] = []
        rec = self.d/'record.json'
        rec.write_text(json.dumps({'sha256': self.osha, 'side': 'server', 'verified': True,
            'qualified': {'feature': {'level': 'invalid', 'date': '2026-12-03', 'evidence': 'fixture'}}}))
        with self.assertRaisesRegex(ValueError, 'invalid source qualifications'):
            self.run_stage(old_record=rec)

    def test_source_record_identity_is_checked(self):
        rec = self.d/'record.json'
        rec.write_text(json.dumps({'sha256': 'wrong', 'side': 'server'}))
        with self.assertRaisesRegex(ValueError, 'record identity mismatch'):
            self.run_stage(old_record=rec)

    def test_function_gaps_are_not_containing_functions(self):
        from identical import owner
        exe = SimpleNamespace(funcs={0x1000: [(0x1000, 0x1004)], 0x1020: [(0x1020, 0x1024)]})
        self.assertIsNone(owner(exe, 0x1010))

    def test_record_peer_relations_are_never_inferred_from_code(self):
        rows = {'feature': {'identical': True, 'reasons': [], 'constants': {'literal': 1}}}
        rec, legacy = qualify.qualification_outputs(rows, self.doc, self.osha, self.nsha, 2, '2026-12-03',
                    {'qualified': {'feature': {'level': 'lab', 'with': ['peer/digest']}}})
        self.assertEqual(rec['qualified'], {})
        self.assertEqual(legacy, {})
        self.assertIn('relations require their own proof', rec['holds'][0]['reason'])


if __name__ == '__main__':
    unittest.main()
