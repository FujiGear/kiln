#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/engine/port.py: its JSON is ShroudForge's byte for byte, its completion rules refuse what they cannot show, and
(with read-only copies) it reproduces Kiln's ported profiles from their sources.

  python3 -I tools/engine/test_port.py
  KILN_ENGINE_BINARIES=<copies> KILN_ENGINE_KFC_DIR=<folder with <side>-<build>/<stem>.kfc> \\
  KILN_ENGINE_REBASE=<tools/engine/rebase/build.sh's sfrebase> python3 -I tools/engine/test_port.py
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import port as p  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
# Kiln's own ports: (new profile, the profile it was ported from). Every other sigdb/engine file is ShroudForge's.
PORTS = [('server/27054986', 'server/26430253')]


def ins(address, mnemonic, ops, raw, disp_off=0, disp_size=0, imm_off=0, imm_size=0):
    return {'a': address, 's': len(raw), 'b': raw, 'm': mnemonic, 'o': ops, 'disp_off': disp_off, 'disp_size': disp_size,
            'imm_off': imm_off, 'imm_size': imm_size, 'rip': 'rip' in ops, 'branch': False}


class Json(unittest.TestCase):
    def test_every_profile_is_written_as_shroudforge_writes_it(self):
        for path in sorted((ROOT / 'sigdb/engine').glob('*/*.json')):
            raw = path.read_text(encoding='utf-8')
            self.assertEqual(p.dumps(json.loads(raw)), raw, path.name)

    def test_pointers(self):
        doc = {'a': {'b': [{'c': 1}]}}
        self.assertEqual(p.pointer_get(doc, '/a/b/0/c'), 1)
        p.pointer_set(doc, '/a/b/0/c', 2)
        self.assertEqual(doc, {'a': {'b': [{'c': 2}]}})


class Operands(unittest.TestCase):
    def test_displacement_immediate_and_bare_memory(self):
        # mov qword ptr [rdi + 0xe195c0], rdx
        self.assertEqual(p.operands(ins(0, 'mov', 'qword ptr [rdi + 0xe195c0], rdx', bytes.fromhex('488997c095e100'), 3, 4)),
                         {'disp': 0xe195c0})
        # mov rax, qword ptr [rdi]: a memory operand without a displacement reads + 0
        self.assertEqual(p.operands(ins(0, 'mov', 'rax, qword ptr [rdi]', bytes.fromhex('488b07'))), {'disp': 0})
        # mov dword ptr [rax], 0x2a
        self.assertEqual(p.operands(ins(0, 'mov', 'dword ptr [rax], 0x2a', bytes.fromhex('c7002a000000'), 0, 0, 2, 4)),
                         {'disp': 0, 'imm': 42})
        # cmp byte ptr [rdi + 0xe195c8], 2: both
        self.assertEqual(p.operands(ins(0, 'cmp', 'byte ptr [rdi + 0xe195c8], 2', bytes.fromhex('80bfc895e10002'), 2, 4, 6, 1)),
                         {'disp': 0xe195c8, 'imm': 2})
        # a negative displacement stays signed
        self.assertEqual(p.operands(ins(0, 'mov', 'byte ptr [rbp - 0x28], 0', bytes.fromhex('c645d800'), 2, 1, 3, 1)),
                         {'disp': -0x28, 'imm': 0})


class FakeImages:
    """counterpart() from a table: (old function, old instruction) -> (old ins, new ins, quality, new function)."""

    def __init__(self, table, how=None):
        self.table, self.how, self.m = table, how or {}, {}

    def counterpart(self, fo, rva):
        return self.table.get((fo, rva), (None, None, 0.0, None))


def store(address, disp):
    raw = bytes.fromhex('488997') + disp.to_bytes(4, 'little')
    return ins(address, 'mov', 'qword ptr [rdi + %#x], rdx' % disp, raw, 3, 4)


class Rules(unittest.TestCase):
    OLD = {'id': 'enshrouded-server-1', 'kfcFormat': 4, 'ecsReadLayout': {'executionEntityManagerOffset': 0x1000}}

    def porter(self, table):
        report = {'partialProfile': json.loads(json.dumps(self.OLD)), 'target': {'kfcFormat': 4}}
        return p.Porter(json.loads(json.dumps(self.OLD)), FakeImages(table), report)

    def consumers(self, *pairs):
        table, items = {}, []
        for k, (old, new, quality) in enumerate(pairs):
            table[(0x10, 0x100 + k)] = (store(0x100 + k, old), store(0x200 + k, new) if new is not None else None, quality, 0x20)
            items.append({'sourceProcedureRva': 0x10, 'sourceInstructionRva': 0x100 + k})
        return table, items

    def test_agreeing_consumers_give_the_new_value(self):
        table, items = self.consumers((0x1000, 0x1c00 + 0x1000, 1.0), (0x1000, 0x2c00, 0.9))
        porter = self.porter(table)
        porter.consumers('/ecsReadLayout/executionEntityManagerOffset', 0x1000, items)
        self.assertEqual(porter.new['ecsReadLayout']['executionEntityManagerOffset'], 0x2c00)
        self.assertEqual(porter.evidence[0]['rule'], 'consumers')

    def test_disagreeing_unpaired_or_reshaped_consumers_refuse(self):
        for pairs in (((0x1000, 0x2c00, 1.0), (0x1000, 0x2c08, 1.0)),  # disagree
                      ((0x1000, None, 0.0),),                            # no counterpart instruction
                      ((0x1000, 0x2c00, 0.6),)):                         # not the same shape
            table, items = self.consumers(*pairs)
            with self.assertRaises(p.PortError):
                self.porter(table).consumers('/ecsReadLayout/executionEntityManagerOffset', 0x1000, items)
        with self.assertRaises(p.PortError):  # a consumer that does not hold the old value
            table, items = self.consumers((0x1008, 0x2c00, 1.0))
            self.porter(table).consumers('/ecsReadLayout/executionEntityManagerOffset', 0x1000, items)

    def test_an_unresolved_field_without_a_rule_refuses(self):
        with self.assertRaises(p.PortError) as caught:
            self.porter({}).run([{'path': '/ecsReadLayout/executionEntityManagerOffset', 'reason': 'x'}])
        self.assertIn('no rule completes it', str(caught.exception))

    def test_a_rule_never_overrides_what_the_rebase_proved(self):
        table, items = self.consumers((0x1000, 0x2c00, 1.0))
        porter = self.porter(table)
        porter.proved['/ecsReadLayout/executionEntityManagerOffset'] = 0x1000
        with self.assertRaises(p.PortError) as caught:
            porter.consumers('/ecsReadLayout/executionEntityManagerOffset', 0x1000, items)
        self.assertIn('the rebase proved', str(caught.exception))

    def test_a_procedure_needs_the_matcher_to_agree(self):
        porter = self.porter({})
        porter.old['systemDependencyLayout'] = {'recordBuilderRva': 0x100}
        porter.new['systemDependencyLayout'] = {'recordBuilderRva': 0x100}
        porter.img.m, porter.img.how = {0x100: 0x180}, {0x100: ('identical', 1.0)}
        porter.procedure('/systemDependencyLayout/recordBuilderRva', {'sourceRva': 0x100, 'targetRva': 0x180})
        self.assertEqual(porter.new['systemDependencyLayout']['recordBuilderRva'], 0x180)
        for m, how in (({0x100: 0x190}, ('identical', 1.0)), ({0x100: 0x180}, ('anchor', 0.7))):
            porter.img.m, porter.img.how = m, {0x100: how}
            with self.assertRaises(p.PortError):
                porter.procedure('/systemDependencyLayout/recordBuilderRva', {'sourceRva': 0x100, 'targetRva': 0x180})


class TemplateUuid(unittest.TestCase):
    PATH = '/ecsReadLayout/entityDefinitionUuidOffset'

    def porter(self, target=0, reader=True):
        profile = {'ecsReadLayout': {'entityDefinitionUuidOffset': 0, 'entityDefinitionPointer': 40,
                                    'entityManagerCount': 344, 'entityManagerTable': 392}}
        # The original entity-to-template reader: map lookup, bound, record slot, definition, UUID load.
        prefix = (bytes.fromhex('48 8D 8F 48 01 00 00 E8 00 00 00 00 48 3B 87 58 01 00 00 73 00 '
                                '48 8B 8F 88 01 00 00 48 8D 04 C1 48 85 C0 74 00 48 8B 00 '
                                '48 85 C0 74 00 48 8B 40 28'))
        at = len(prefix)
        old = ins(at, 'movups', 'xmm0, xmmword ptr [rax]', bytes.fromhex('0f1000'))
        new = None if target is None else ins(0x200, 'movups', 'xmm0, xmmword ptr [rax + %#x]' % target,
                                             bytes.fromhex('0f1040') + bytes([target]), 3, 1)
        images = FakeImages({(0x10, at): (old, new, 1.0, 0x20)})
        class Binary:
            img = prefix + old['b'] if reader else b'\xcc' * 128

            def func_of(self, rva):
                return 0x10

            def function_insns(self, rva):
                return [old]
        images.a = Binary()
        return p.Porter(profile, images, {'partialProfile': json.loads(json.dumps(profile))})

    def test_missing_or_unpaired_template_reader_refuses(self):
        for porter in (self.porter(reader=False), self.porter(target=None)):
            with self.assertRaises(p.PortError) as caught:
                porter.run([{'path': self.PATH, 'reason': 'original-layout-owner-consumer-not-established'}])
            self.assertIn(self.PATH, str(caught.exception))

    def test_template_reader_derives_instead_of_copying_the_old_offset(self):
        for target in (0, 16):
            porter = self.porter(target=target)
            result = porter.run([{'path': self.PATH, 'reason': 'original-layout-owner-consumer-not-established'}])
            self.assertEqual(result['ecsReadLayout']['entityDefinitionUuidOffset'], target)
            self.assertEqual(porter.evidence[0]['rule'], 'consumers')


def kfc_of(side, build, target):
    stem = Path(target).stem + '.kfc'
    for base in (os.environ.get('KILN_ENGINE_BINARIES'), os.environ.get('KILN_ENGINE_KFC_DIR')):
        if base and (Path(base) / ('%s-%s' % (side, build)) / stem).is_file():
            return Path(base) / ('%s-%s' % (side, build)) / stem
    return None


@unittest.skipUnless(os.environ.get('KILN_ENGINE_BINARIES') and os.environ.get('KILN_ENGINE_REBASE'),
                     'KILN_ENGINE_BINARIES (read-only exe copies) and KILN_ENGINE_REBASE (sfrebase) not set')
class Reproduce(unittest.TestCase):
    def test_kilns_ports_come_out_of_their_sources(self):
        base = Path(os.environ['KILN_ENGINE_BINARIES'])
        for new, old in PORTS:
            profile = json.loads((ROOT / 'sigdb/engine' / (old + '.json')).read_text())
            side, build = new.split('/')
            old_exe = base / ('%s-%s' % tuple(old.split('/'))) / profile['target']
            new_exe = base / ('%s-%s' % (side, build)) / profile['target']
            kfc = kfc_of(side, build, profile['target'])
            if not kfc:
                self.skipTest('no %s for %s (KILN_ENGINE_KFC_DIR)' % (Path(profile['target']).stem + '.kfc', new))
            with tempfile.TemporaryDirectory() as tmp:
                report, out = Path(tmp) / 'report.json', Path(tmp) / 'profile.json'
                done = subprocess.run([os.environ['KILN_ENGINE_REBASE'], str(old_exe), str(new_exe),
                                       str(ROOT / 'sigdb/engine' / (old + '.json')), 'enshrouded-%s-%s' % (side, build),
                                       str(report), str(kfc)], capture_output=True, text=True)
                self.assertIn(done.returncode, (0, 2), done.stderr)
                done = subprocess.run([sys.executable, '-I', str(Path(p.__file__)), '--profile',
                                       str(ROOT / 'sigdb/engine' / (old + '.json')), '--old', str(old_exe), '--new', str(new_exe),
                                       '--rebase', str(report), '--build', build, '--out', str(out)], capture_output=True, text=True)
                self.assertEqual(done.returncode, 0, done.stderr[-3000:])
                self.assertEqual(out.read_text(), (ROOT / 'sigdb/engine' / (new + '.json')).read_text(), new)


if __name__ == '__main__':
    unittest.main()
