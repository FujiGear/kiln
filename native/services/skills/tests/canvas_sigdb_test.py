#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Static proofs of kiln.skills.canvas's names (sigdb/symbols/client.d/skills-canvas.json, feature skills.canvas, lane
gel-skilltree, 0.2.0-dev.32.13) on explicit read-only client exes; nothing is run and no file is changed.

    python3 -I native/services/skills/tests/canvas_sigdb_test.py [client.exe ...]

Without arguments it takes KILN_CLIENT_EXE and the three measured clients under /mnt/Dongus/kiln-wave/sfi/out/binaries
(26430625, 27054636, 27063612) when they exist; a missing exe is skipped, and with none the test is. Per exe:
  1. every pattern of skills-canvas.json matches exactly once (the page's state lookups inside skills/TreePage);
  2. on 27054636 and 27063612 the composed client set resolves skills.canvas, the tree lookup calls Kiln's own
     ui/UiFrameState and ui/UiStateIsNew, and the captured hashes and sizes are the ones GreeneyeDS' Find has for the
     build of 2026-12-01 (find-enshrouded src/skills.cpp: tree 0x63a805ac6a134425 / 0x5e08, canvas 0x533fcbac610aea36);
  3. only 27063612 is in the feature's qualification, and its measured constants are this exe's (the fixed ones the
     file's own values);
  4. on 26430625 (another layout: Find's notes give it other hashes and offsets) the canvas lookup does not resolve, so
     the feature is off there.
"""
import copy
import hashlib
import os
import sys
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
from peimg import Image  # noqa: E402
from sides import compose  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

BIN = Path('/mnt/Dongus/kiln-wave/sfi/out/binaries')
KNOWN = {'5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77': 26430625,
         '9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c': 27054636,
         '20f1d447dffba3f027295ce8923296305b3ca7cd3db7e582c6030b958c306e9d': 27063612}
checks = 0


def check(ok, text):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(text)
    print('PASS ' + text, flush=True)


def hits(image, pattern, lo=None, hi=None):
    rx, _, _ = parse(pattern)
    n, i = 0, image.text_va if lo is None else lo
    end = image.text_va + len(image.text) if hi is None else hi
    while True:
        m = rx.search(image.img, i, end)
        if not m:
            return n
        n += 1
        i = m.start() + 1


def one(exe, parts, doc):
    raw = Path(exe).read_bytes()
    sha = hashlib.sha256(raw).hexdigest()
    build = KNOWN.get(sha)
    print(f'---- client {build} ({sha[:8]})')
    image = Image(exe)
    own = parts['skills-canvas.json']
    feat = own['features']['skills.canvas']
    found, consts, feats = Resolver(image, copy.deepcopy(doc)).run()
    if build == 26430625:
        check(not feats.get('skills.canvas'), f'{build}: skills.canvas stays off (the canvas lookup has another shape)')
        return
    check(bool(feats.get('skills.canvas')), f'{build}: skills.canvas resolves')
    page = found['skills/TreePage']['rva']
    for name, sym in own['symbols'].items():
        for st in sym['find']:
            scope = st.get('scope')
            lo = page if scope else None
            hi = page + scope['size'] if scope else None
            n = hits(image, st['pattern'], lo, hi)
            check(n == 1, f'{build}: {name}\'s pattern matches exactly once{" in the page" if scope else ""} ({n})')
    c = {n: consts[n]['value'] for n in feat['constants']}
    tree = (c['skills/tree.hash_hi'] & 0xffffffff) << 32 | (c['skills/tree.hash_lo'] & 0xffffffff)
    canvas = (c['skills/canvas.hash_hi'] & 0xffffffff) << 32 | (c['skills/canvas.hash_lo'] & 0xffffffff)
    check(tree == 0x63a805ac6a134425 and c['skills/tree.state_size'] == 0x5e08, f'{build}: the tree block is Find\'s (hash, size)')
    check(canvas == 0x533fcbac610aea36, f'{build}: the canvas block is Find\'s (hash)')
    for name, d in own['constants'].items():
        if 'value' in d:
            check(c[name] == d['value'], f'{build}: {name} = {d["value"]:#x}')
    row = next((b for b in feat['qualification']['builds'] if b['exe_sha256'] == sha), None)
    if build == 27063612:
        check(row is not None and row['steam_build'] == build, f'{build}: skills.canvas is qualified for this build')
        check(set(row['constants']) == set(feat['constants']) and all(c[n] == v for n, v in row['constants'].items()),
              f'{build}: skills.canvas\'s measured constants are this exe\'s')
    else:
        check(row is None, f'{build}: skills.canvas is not qualified (Find\'s offsets were measured on 27063612)')


def main(argv):
    exes = list(argv) if argv else []
    if not exes:
        if os.environ.get('KILN_CLIENT_EXE'):
            exes.append(os.environ['KILN_CLIENT_EXE'])
        for b in ('client-26430625', 'client-27054636', 'client-27063612'):
            p = BIN / b / 'enshrouded.exe'
            if p.is_file():
                exes.append(str(p))
    exes = [e for e in dict.fromkeys(exes) if Path(e).is_file()]
    if not exes:
        print('skills canvas sigdb: no client exe: skipped')
        return 0
    parts = {name: d for name, d, _ in compose('client')}
    check('skills-canvas.json' not in {n for n, _, _ in compose('server')}, 'the file is client-only (client.d)')
    doc = {'symbols': {}, 'constants': {}, 'features': {}}
    for d in parts.values():
        for k in ('symbols', 'constants', 'features'):
            doc[k].update(copy.deepcopy(d.get(k, {})))
    for exe in exes:
        one(exe, parts, doc)
    print(f'skills canvas sigdb: {checks} checks passed')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
