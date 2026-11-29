#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests of tools/gate/gate_check.py on a throwaway repository: an untagged new file with game-memory access fails, a
binder tag or an inventory allowlist row passes, an exempt tag outside the closed classes fails, a pending row passes
(and fails with --strict), a stale row is listed. python3 -I tools/gate/test_gate_check.py"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
CHECK = os.path.join(HERE, 'gate_check.py')


class GateCheck(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(prefix='gate-check-')
        os.makedirs(os.path.join(self.root, 'native/services/x'))
        os.makedirs(os.path.join(self.root, 'tools/gate'))
        os.makedirs(os.path.join(self.root, 'sigdb/symbols/server.d'))
        with open(os.path.join(self.root, 'sigdb/symbols/server.d/a.json'), 'w') as f:
            f.write('{"symbols": {"combat/set_health": {}}}')
        self.inv = ['# header\n']
        subprocess.run(['git', 'init', '-q', self.root], check=True)

    def tearDown(self):
        shutil.rmtree(self.root)

    def put(self, path, text):
        p = os.path.join(self.root, path)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'w') as f:
            f.write(text)
        subprocess.run(['git', '-C', self.root, 'add', path], check=True)

    def run_check(self, *args):
        with open(os.path.join(self.root, 'tools/gate/inventory.tsv'), 'w') as f:
            f.writelines(self.inv)
        r = subprocess.run([sys.executable, '-I', CHECK, '--root', self.root, *args], capture_output=True, text=True)
        return r.returncode, r.stdout

    def test_untagged_new_access_fails(self):
        self.put('native/services/x/new.cpp', 'int f(uintptr_t a) { return *reinterpret_cast<int*>(a) = 3; }\n')
        rc, out = self.run_check()
        self.assertEqual(rc, 1, out)
        self.assertIn('native/services/x/new.cpp:1: game-memory access outside the Gate', out)

    def test_sigdb_name_is_access(self):
        self.put('native/services/x/sym.cpp', 'const char* n = "combat/set_health";\n')
        rc, out = self.run_check()
        self.assertEqual(rc, 1, out)
        self.assertIn('sigdb 1', out)

    # the Gate's switch API (DESIGN 3.3) in its five places: they agree, or gate-check fails naming the one that differs
    def put_switch(self, v, cs=None, doc=None):
        cs = cs or v
        self.put('native/services/content/tests/gate_generation_cases.json', '{"about": "x", "switchApi": "%s", "cases": []}\n' % v)
        self.put('managed/Kiln.Host/GateGeneration.cs', '    public const string SwitchApi = "%s";\n' % cs)
        self.put('native/services/content/registry/stage_generation.h', 'inline constexpr const char* kSwitchApi = "%s";\n' % v)
        self.put('crates/kiln-manage/src/manifest.rs', 'pub const GATE_SWITCH_API: &str = "%s";\n' % v)
        self.put('schema/kiln.mod.schema.json', '{"d": "At or above the Gate\'s switch API (%s, the mod API of the release that ships the Gate)."}\n' % v)
        self.put('docs/kiln/modding/manifest.md', "`kilnBuild.api`, or a data-only mod's `apiVersion` lower bound, is at least the Gate's switch API (%s), else 0.\n" % (doc or v))

    def test_switch_api_places_agree(self):
        self.put_switch('0.2.32')
        rc, out = self.run_check()
        self.assertEqual(rc, 0, out)
        self.assertIn('switch API 0.2.32', out)

    def test_switch_api_drift_fails(self):
        self.put_switch('0.2.32', cs='0.2.31')
        rc, out = self.run_check()
        self.assertEqual(rc, 1, out)
        self.assertIn("managed/Kiln.Host/GateGeneration.cs: the Gate's switch API is 0.2.31", out)

    # review-base3: the manifest page says the switch to mod authors (it said 0.2.29 after the switch had moved twice)
    def test_switch_api_manifest_page_drift_fails(self):
        self.put_switch('0.2.32', doc='0.2.29')
        rc, out = self.run_check()
        self.assertEqual(rc, 1, out)
        self.assertIn("docs/kiln/modding/manifest.md: the Gate's switch API is 0.2.29", out)

    def test_switch_api_missing_place_fails(self):
        self.put_switch('0.2.32')
        os.remove(os.path.join(self.root, 'crates/kiln-manage/src/manifest.rs'))
        rc, out = self.run_check()
        self.assertEqual(rc, 1, out)
        self.assertIn("crates/kiln-manage/src/manifest.rs: the Gate's switch API is not there", out)

    def test_binder_tag_passes(self):
        self.put('native/services/x/bind.cpp', '// gate: binder creatureState (kiln.combat)\nint f(uintptr_t a) { return *reinterpret_cast<int*>(a) = 3; }\n')
        rc, out = self.run_check()
        self.assertEqual(rc, 0, out)
        self.assertIn('1 tagged', out)

    def test_exempt_class_closed(self):
        self.put('native/services/x/ok.cpp', '// gate: exempt process plumbing\nbool g() { return seh_copy(0, 0, 1); }\n')
        self.put('native/services/x/bad.cpp', '// gate: exempt convenience\nbool g() { return seh_copy(0, 0, 1); }\n')
        rc, out = self.run_check()
        self.assertEqual(rc, 1, out)
        self.assertIn('"gate: exempt convenience" is not a closed class', out)
        self.assertNotIn('ok.cpp:', out.split('FAIL', 1)[1] if 'FAIL' in out else '')

    def test_inventory_exempt_class_closed(self):
        # the allowlist is the closed set too: an inventory row exempt for a class outside it fails
        self.put('native/services/x/conv.cpp', 'bool g() { return seh_copy(0, 0, 1); }\n')
        self.inv += ['native/services/x/conv.cpp\tG1a\texempt:convenience\tx\n']
        rc, out = self.run_check()
        self.assertEqual(rc, 1, out)
        self.assertIn('native/services/x/conv.cpp: inventory class "exempt:convenience" is not a closed class', out)

    def test_inventory_allowlist_and_pending(self):
        self.put('native/services/x/plumb.cpp', 'bool g() { return seh_copy(0, 0, 1); }\n')
        self.put('native/services/x/todo.cpp', 'bool g() { return seh_copy(0, 0, 1); }\n')
        self.inv += ['native/services/x/plumb.cpp\tG1a\texempt:process plumbing\tx\n',
                     'native/services/x/todo.cpp\tG7\troute\tcreatureState binder\n']
        rc, out = self.run_check()
        self.assertEqual(rc, 0, out)
        self.assertIn('1 exempt, 1 pending (G7 1)', out)
        rc, out = self.run_check('--strict')
        self.assertEqual(rc, 1, out)
        self.assertIn('todo.cpp:1: still outside the Gate', out)

    def test_stale_rows_and_comments(self):
        self.put('native/services/x/clean.cpp', '// seh_copy(0, 0, 1) in a comment is not access\nint f() { return 1; }\n')
        self.inv += ['native/services/x/clean.cpp\tG8\troute\tx\n', 'native/services/x/gone.cpp\tG8\troute\tx\n']
        rc, out = self.run_check()
        self.assertEqual(rc, 0, out)
        self.assertIn('stale inventory row: native/services/x/clean.cpp (no access found now)', out)
        self.assertIn('stale inventory row: native/services/x/gone.cpp (gone)', out)

    def test_tests_are_not_scanned(self):
        self.put('native/services/x/tests/fake.cpp', 'bool g() { return seh_copy(0, 0, 1); }\n')
        self.put('native/services/x/y_test.cpp', 'bool g() { return seh_copy(0, 0, 1); }\n')
        rc, out = self.run_check()
        self.assertEqual(rc, 0, out)


if __name__ == '__main__':
    unittest.main()
