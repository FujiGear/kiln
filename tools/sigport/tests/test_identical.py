# SPDX-License-Identifier: MIT
"""Adversarial byte proofs: relocation only, never skeletons or cached hashes."""
import io
import pickle
import struct
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import loadpkl


def image(body, start=0x1000, extra=b''):
    mem = bytes(start) + body + extra
    return SimpleNamespace(img=mem, funcs={start: [(start, start + len(body))]},
                           sections={'.text': (0x1000, len(mem) - 0x1000)}, base=0x140000000)


class ByteProof(unittest.TestCase):
    def proof(self, old, new, mapping=None):
        from identical import BodyProof
        return BodyProof(old, new, mapping or {0x1000: 0x1000})

    def test_literal_and_register_changes_are_not_relocations(self):
        old = image(bytes.fromhex('b8 01 00 00 00 c3'))
        for code in ('b8 02 00 00 00 c3', 'b9 01 00 00 00 c3'):
            self.assertFalse(self.proof(old, image(bytes.fromhex(code))).compare(0x1000, 0x1000)['identical'])

    def test_operand_size_prefix_does_not_shorten_rip_displacement(self):
        old = image(bytes.fromhex('66 0f 6f 05 10 00 00 00 c3'), extra=bytes(64))
        new = image(bytes.fromhex('66 0f 6f 05 20 00 00 00 c3'), extra=bytes(64))
        self.assertTrue(self.proof(old, new).compare(0x1000, 0x1000)['identical'])

    def test_rip_displacement_only_is_masked(self):
        old = image(bytes.fromhex('48 8b 05 10 00 00 00 c3'), extra=bytes(64))
        new = image(bytes.fromhex('48 8b 05 20 00 00 00 c3'), extra=bytes(64))
        row = self.proof(old, new).compare(0x1000, 0x1000)
        self.assertTrue(row['identical'], row)
        self.assertEqual(row['masked_bytes'], 4)
        self.assertFalse(self.proof(old, image(bytes.fromhex('48 8b 0d 20 00 00 00 c3'), extra=bytes(64)))
                         .compare(0x1000, 0x1000)['identical'])

    def test_call_target_must_have_a_consistent_mapping(self):
        old = image(b'\xe8' + struct.pack('<i', 0x2000 - 0x1005) + b'\xc3')
        new = image(b'\xe8' + struct.pack('<i', 0x3000 - 0x1005) + b'\xc3')
        self.assertFalse(self.proof(old, new).compare(0x1000, 0x1000)['identical'])
        p = self.proof(old, new, {0x1000: 0x1000, 0x2000: 0x3000})
        self.assertTrue(p.compare(0x1000, 0x1000)['identical'])

    def test_internal_branch_may_not_retarget_even_when_bytes_equal(self):
        old = image(bytes.fromhex('eb 00 90 c3'))
        new = image(bytes.fromhex('eb 01 90 c3'))
        self.assertFalse(self.proof(old, new).compare(0x1000, 0x1000)['identical'])

    def test_unmapped_unchanged_relative_call_is_not_implicitly_identical(self):
        old = image(bytes.fromhex('e8 10 00 00 00 c3'))
        new = image(bytes.fromhex('e8 10 00 00 00 c3'), start=0x1010)
        self.assertFalse(self.proof(old, new, {0x1000: 0x1010}).compare(0x1000, 0x1010)['identical'])

    def test_truncated_decode_and_range_differences_hold(self):
        for a, b in [('0f', '0f'), ('90 c3', '90 90 c3')]:
            old, new = image(bytes.fromhex(a)), image(bytes.fromhex(b))
            self.assertFalse(self.proof(old, new).compare(0x1000, 0x1000)['identical'])

    def test_mapping_is_bijective(self):
        old = new = image(b'\xc3')
        p = self.proof(old, new, {0x1000: 0x1000, 0x2000: 0x1000})
        self.assertFalse(p.compare(0x1000, 0x1000)['identical'])

    def test_switch_table_targets_and_bound_are_checked(self):
        # cmp eax,1; ja ret; mov eax,[rax*4+RVA]; ret; two RVA entries (not instructions)
        def make(target):
            code = bytes.fromhex('83 f8 01 77 07 8b 04 85') + struct.pack('<I', 0x1010) + b'\xc3' + b'\xcc'*3
            code += struct.pack('<II', 0x100c, target)
            return image(code)
        self.assertTrue(self.proof(make(0x100c), make(0x100c)).compare(0x1000, 0x1000)['identical'])
        self.assertFalse(self.proof(make(0x100c), make(0x100b)).compare(0x1000, 0x1000)['identical'])

    def test_indirect_import_call_may_not_switch_imports(self):
        old = image(bytes.fromhex('ff 15 10 00 00 00 c3'), extra=bytes(64))
        new = image(bytes.fromhex('ff 15 20 00 00 00 c3'), extra=bytes(64))
        old.imports = {0x1016: 'runtime!a'}
        new.imports = {0x1026: 'runtime!b'}
        self.assertFalse(self.proof(old, new).compare(0x1000, 0x1000)['identical'])
        new.imports[0x1026] = 'runtime!a'
        self.assertTrue(self.proof(old, new).compare(0x1000, 0x1000)['identical'])

    def test_overwritten_image_base_is_not_a_switch_relocation(self):
        def make(table):
            code = b'\x48\x8d\x0d' + struct.pack('<i', -0x1007)
            code += bytes.fromhex('48 89 d1 83 f8 01 77 07 8b 84 81') + struct.pack('<I', table) + b'\xc3'
            exe = image(code)
            mem = bytearray(0x2400)
            mem[0x1000:0x1000+len(code)] = code
            struct.pack_into('<II', mem, table, 0x1016, 0x1016)
            exe.img = bytes(mem)
            exe.sections['.rdata'] = (0x2000, 0x400)
            return exe
        old, new = make(0x2000), make(0x2020)
        self.assertFalse(self.proof(old, new).compare(0x1000, 0x1000)['identical'])

    def test_missing_function_is_not_identical(self):
        old = new = image(b'\xc3')
        self.assertFalse(self.proof(old, new).compare(0x999, 0x1000)['identical'])


class RestrictedCache(unittest.TestCase):
    def test_globals_are_rejected_without_executing_them(self):
        class Payload:
            def __reduce__(self):
                return eval, ('1 + 1',)
        with self.assertRaisesRegex(pickle.UnpicklingError, 'blocked'):
            loadpkl.R(io.BytesIO(pickle.dumps(Payload()))).load()

    def test_study_cache_container_types(self):
        from array import array
        data = {'funcs': {1: [(1, 2)]}, 'feat': {1: {'m': array('I', [3]), 's': {4}}}}
        self.assertEqual(loadpkl.R(io.BytesIO(pickle.dumps(data, protocol=5))).load(), data)

    def test_a_refused_cache_is_a_refused_input_for_every_tool(self):
        # A blocked class, a malformed file or a cache that is no field map is a refused input (ValueError: exit 2 in
        # port.py and qualify.py), never an uncaught crash whose exit 1 reads as an ordinary incomplete port.
        import json
        import tempfile
        import port
        import qualify
        from exeinfo import sha256
        from test_sigport import build_pe, h

        class Payload:
            def __reduce__(self):
                return eval, ('1 + 1',)
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            old, new = root/'old.exe', root/'new.exe'
            build_pe(old, [([h('B8 11 22 33 44 C3')], True)])
            build_pe(new, [([h('B8 11 22 33 44 C3')], True)])
            defs = root/'server.json'
            defs.write_text(json.dumps({'symbols': {'Fn': {'find': [{'pattern': 'B8 11 22 33 44 C3'}]}},
                                        'features': {'feature': {'symbols': ['Fn']}}}))
            cache = root/'cache'
            cache.mkdir()
            for name, data in (('blocked', pickle.dumps(Payload())), ('truncated', pickle.dumps({'a': 1})[:-3]),
                               ('not a map', pickle.dumps([1, 2]))):
                with self.subTest(cache=name):
                    (cache/f'{sha256(old)}.v3.pkl').write_bytes(data)
                    with self.assertRaises(ValueError):
                        qualify.ProofImage(old, cache)
                    rc = port.main(['--old', str(old), '--new', str(new), '--defs', str(defs),
                                    '--out', str(root/'out'), '--cache', str(cache), '--quiet'])
                    self.assertEqual(rc, 2)


if __name__ == '__main__':
    unittest.main()
