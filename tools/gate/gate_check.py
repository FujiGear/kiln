#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gate-check: keeps "nothing else touches game data" true (DESIGN.md 1.13, owner decision D1).

Scans every non-test C/C++ source under native/ (git ls-files) for game-memory access patterns: SEH/guarded copies and
reads, raw writes (pointer stores through casts, memcpy into cast addresses, seh_write, write_u32-style helpers,
VirtualProtect, write batches), game calls through function-pointer casts, hook installs, singleton lookups, KilnApi
symbol/constant lookups, sigdb symbol or constant names (sigdb/symbols/*.d) and kiln.content store layer calls. The
patterns are G0's inventory scanner's (out/gate-design/tools/scan_native.py), so a file is flagged exactly when the
inventory would list it.

A flagged file passes when:
  - it carries a tag line   // gate: binder <kind>   (its accesses are a Gate binder's or back-end's), or
                            // gate: exempt <class>  (a closed class: process plumbing, kiln record, offline cook, lab tier);
  - or tools/gate/inventory.tsv lists it exempt (the allowlist, DESIGN 8.0's classes; a row exempt for another class
    fails);
  - or the inventory lists it with its lane's route still to do ("pending"; --strict fails these: the TM3/INT3 gate,
    once every round-3 lane landed).
Everything else fails: a new file that reads or writes game memory outside the Gate, a tag with a class outside the
closed set, or the Gate's switch API (DESIGN 3.3) differing between its six places (SWITCH_PLACES). Inventory rows whose file no longer has a hit (or no longer exists) are listed as stale (not a failure).

  python3 -I tools/gate/gate_check.py [--root <repo>] [--strict] [--list] [--json <out>]
Exit 0: passed; 1: a finding; 2: could not run. The last line is the result.
"""
import argparse
import collections
import glob
import json
import os
import re
import subprocess
import sys

EXEMPT_CLASSES = ('process plumbing', 'kiln record', 'offline cook', 'lab tier')
TAG = re.compile(r'^\s*(?://|/\*|\*)\s*gate:\s*(binder|exempt)\s+([A-Za-z0-9 ._/-]+?)\s*(?:\*/)?\s*(?:\(.*)?$')
LIT = re.compile(r'"([A-Za-z0-9_]+/[A-Za-z0-9_.:@<>\-]+)"')
PATTERNS = {
    'hook': re.compile(r'\.install\(|\binstall_hook\w*\(|\bhook_install\w*\(|\bKilnHook\b|->hook\w*\(|\bcreate_hook\w*\(|'
                       r'\bmid_hook\w*\(|\bwrap_program\w*\(|\binstall_detour\w*\('),
    'write': re.compile(r'\*reinterpret_cast<[^;]*?\*>\([^;]*?\)\s*=(?!=)|reinterpret_cast<[^;]*?\*>\([^;]*?\)\[[^;\]]*\]\s*=(?!=)|'
                        r'\bseh_write\w*\(|\bgate_write\(|ecs_gate_write\(|\bwrite_(u8|u16|u32|u64|i32|f32|bytes|field|value|mem|guid)\(|'
                        r'\bput_f32\(|\bwrite_batch\(|VirtualProtect|WriteProcessMemory|'
                        r'\b(std::)?memcpy\(\s*reinterpret_cast<(void|uint8_t|char|std::uint8_t)\s*\*>\(|\bpatch_code\w*\(|\bguarded_write\w*\('),
    'read': re.compile(r'\bseh_(copy|read)\w*\(|\bguarded_(copy|read)\w*\(|\btry_read\w*\(|reinterpret_cast<const [^;]*?\*>\(|->copy\('),
    'call': re.compile(r'reinterpret_cast<\s*\w*Fn\w*\s*>\(|reinterpret_cast<[^>]*\(\s*\*\s*\)\([^>]*\)>\('),
    'singleton': re.compile(r'\bsingleton\(\s*\w'),
    'lookup': re.compile(r'->symbol\(|->constant\(|\bsym\(\s*"|\bconst_of\(|\bresolve_symbol\('),
    'store': re.compile(r'\bstore_(put|put_eval|put_prepared|drop|flush|set_gate)\w*\('),
}


def sigdb_names(root):
    names = set()
    for f in glob.glob(os.path.join(root, 'sigdb/symbols/*.d/*.json')):
        try:
            d = json.load(open(f, encoding='utf-8'))
        except (OSError, ValueError):
            continue
        for k in ('symbols', 'constants', 'features', 'structs'):
            v = d.get(k)
            if isinstance(v, dict):
                names.update(n.lstrip('@') for n in v)
    return names


def sources(root):
    out = subprocess.run(['git', '-C', root, 'ls-files', 'native'], capture_output=True, text=True, check=True).stdout.split()
    return [f for f in out if re.search(r'\.(cpp|h|hpp|c)$', f) and '/tests/' not in f and '/third_party/' not in f
            and '/spikes/' not in f and not f.endswith('_test.cpp')]


def scan(root, path, names):
    hits = collections.Counter()
    first = None
    tags = []
    try:
        lines = open(os.path.join(root, path), encoding='utf-8', errors='replace').read().split('\n')
    except OSError:
        return hits, first, tags
    for i, line in enumerate(lines, 1):
        m = TAG.match(line)
        if m:
            tags.append((m.group(1), m.group(2).strip(), i))
        s = line.strip()
        if s.startswith('//') or s.startswith('*') or s.startswith('/*'):
            continue
        for k, rx in PATTERNS.items():
            n = len(rx.findall(line))
            if n:
                hits[k] += n
                first = first or i
        for lit in LIT.findall(line):
            if lit in names:
                hits['sigdb'] += 1
                first = first or i
    return hits, first, tags


# The Gate's switch API (DESIGN 3.3): the mod API of the release that ships the Gate, written in six places that must agree
# (the generation cases are the reference all three readers' tests compare with; the schema text and the manifest page say it
# to mod authors). A release before the Gate that takes the switch's mod API first moves it here, in all six at once
# (docs/kiln/launcher/releasing.md, "The Gate's switch API").
SWITCH_CASES = 'native/services/content/tests/gate_generation_cases.json'
SWITCH_PLACES = (
    (SWITCH_CASES, re.compile(r'"switchApi":\s*"([^"]+)"')),
    ('managed/Kiln.Host/GateGeneration.cs', re.compile(r'public const string SwitchApi = "([^"]+)";')),
    ('native/services/content/registry/stage_generation.h', re.compile(r'kSwitchApi = "([^"]+)";')),
    ('crates/kiln-manage/src/manifest.rs', re.compile(r'pub const GATE_SWITCH_API: &str = "([^"]+)";')),
    ('schema/kiln.mod.schema.json', re.compile(r"the Gate's switch API \(([0-9][0-9.]*[0-9])")),
    # review-base3: what mod authors read (it still said 0.2.29 after the switch had moved to 0.2.31 and 0.2.32; INT3d: 0.2.33)
    ('docs/kiln/modding/manifest.md', re.compile(r"at least the Gate's switch API \(([0-9][0-9.]*[0-9])\)")),
)


def switch_api(root):
    """(the switch API or None, findings): every place says the cases' value; a tree without the cases has no switch."""
    if not os.path.exists(os.path.join(root, SWITCH_CASES)):
        return None, []
    found, findings = {}, []
    for path, rx in SWITCH_PLACES:
        try:
            m = rx.search(open(os.path.join(root, path), encoding='utf-8').read())
        except OSError:
            m = None
        if not m:
            findings.append('%s: the Gate\'s switch API is not there (it must say the same as %s)' % (path, SWITCH_CASES))
        else:
            found[path] = m.group(1)
    ref = found.get(SWITCH_CASES)
    for path, v in found.items():
        if ref is not None and v != ref:
            findings.append('%s: the Gate\'s switch API is %s, %s says %s: the six places move together (DESIGN 3.3)' % (path, v, SWITCH_CASES, ref))
    return ref, findings


def inventory(root):
    rows = {}
    p = os.path.join(root, 'tools/gate/inventory.tsv')
    for line in open(p, encoding='utf-8'):
        if line.startswith('#') or not line.strip():
            continue
        c = line.rstrip('\n').split('\t')
        if len(c) < 3:
            raise SystemExit('gate-check: inventory.tsv: a row without path, lane and class: ' + line.strip())
        rows[c[0]] = {'lane': c[1], 'class': c[2], 'route': c[3] if len(c) > 3 else ''}
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--root', default=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
    ap.add_argument('--strict', action='store_true', help='pending inventory rows fail too (TM3/INT3)')
    ap.add_argument('--list', action='store_true', help='list every flagged file and its standing')
    ap.add_argument('--json', help='write the findings as JSON here')
    a = ap.parse_args()
    try:
        names = sigdb_names(a.root)
        inv = inventory(a.root)
        files = sources(a.root)
    except (OSError, subprocess.CalledProcessError) as e:
        print('gate-check: could not run: %s' % e)
        return 2
    counts = collections.Counter()
    findings, pending, stale, listing = [], collections.Counter(), [], []
    switch, findings = switch_api(a.root)
    flagged = set()
    # the allowlist is the closed set too: an inventory row may only be exempt for one of the closed classes
    for f, row in sorted(inv.items()):
        if row['class'].startswith('exempt:') and row['class'][len('exempt:'):] not in EXEMPT_CLASSES:
            findings.append('%s: inventory class "%s" is not a closed class (%s)' % (f, row['class'], ', '.join(EXEMPT_CLASSES)))
    for f in files:
        hits, first, tags = scan(a.root, f, names)
        for kind, cls, line in tags:
            if kind == 'exempt' and cls not in EXEMPT_CLASSES:
                findings.append('%s:%d: "gate: exempt %s" is not a closed class (%s)' % (f, line, cls, ', '.join(EXEMPT_CLASSES)))
        if not hits:
            continue
        flagged.add(f)
        what = ', '.join('%s %d' % kv for kv in sorted(hits.items()))
        row = inv.get(f)
        if tags:
            standing = 'tagged ' + '; '.join('%s %s' % (k, c) for k, c, _ in tags)
            counts['tagged'] += 1
        elif row and row['class'].startswith('exempt:'):
            standing = row['class'].replace(':', ' ')
            counts['exempt'] += 1
        elif row:
            standing = 'pending %s' % row['lane']
            pending[row['lane']] += 1
            counts['pending'] += 1
            if a.strict:
                findings.append('%s:%d: still outside the Gate (%s; lane %s: %s)' % (f, first, what, row['lane'], row['route']))
        else:
            standing = 'NOT IN THE GATE'
            findings.append('%s:%d: game-memory access outside the Gate (%s): move it behind a binder and tag the file '
                            '"// gate: binder <kind>", or "// gate: exempt <class>" for %s' % (f, first, what, ', '.join(EXEMPT_CLASSES)))
        listing.append((f, first, what, standing))
    for f, row in sorted(inv.items()):
        if f not in flagged:
            stale.append('%s (%s)' % (f, 'gone' if not os.path.exists(os.path.join(a.root, f)) else 'no access found now'))
    if a.list:
        for f, first, what, standing in listing:
            print('  %-60s %-28s %s' % ('%s:%s' % (f, first), standing, what))
    for s in stale:
        print('gate-check: stale inventory row: ' + s)
    for x in findings:
        print('gate-check: FAIL ' + x)
    if a.json:
        json.dump({'files': len(files), 'flagged': len(flagged), 'counts': counts, 'pending': pending, 'stale': stale,
                   'findings': findings}, open(a.json, 'w'), indent=1, sort_keys=True)
    lanes = ', '.join('%s %d' % kv for kv in sorted(pending.items(), key=lambda kv: (len(kv[0]), kv[0])))
    summary = '%d files scanned, %d with game-memory access: %d tagged, %d exempt, %d pending%s' % (
        len(files), len(flagged), counts['tagged'], counts['exempt'], counts['pending'], ' (' + lanes + ')' if lanes else '')
    if switch:
        summary += '; switch API %s' % switch
    if findings:
        print('gate-check: FAILED: %d finding(s); %s' % (len(findings), summary))
        return 1
    print('gate-check: OK%s: %s' % (' (strict)' if a.strict else '', summary))
    return 0


if __name__ == '__main__':
    sys.exit(main())
