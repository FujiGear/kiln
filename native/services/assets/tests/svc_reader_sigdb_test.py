#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""0.2.0-dev.32.16 (pr-s5-hooks): where the resource service keeps its content reader comes from the build (sigdb
assets/svc.reader, the d8 of ContentSubmit's `mov rcx,[r14+d8]` right before it calls KfcContentMap) instead of a +8 in
kiln-assets. Read as files, never run.

    python3 -I native/services/assets/tests/svc_reader_sigdb_test.py [--exe <enshrouded.exe | enshrouded_server.exe>] ...

Checks: hooks.cpp reads the slot from sigdb (after assets.content's own check) and compiles none in; the constant is an
input of assets.content alone; on every exe given it is 8, equal to the slot ResourceInit stores the reader into
(`mov [rsi+d8],rdx` with rsi = S), and a pattern that no longer captures it turns off exactly assets.content.
"""
import argparse
import copy
import hashlib
import re
import sys
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
from peimg import Image  # noqa: E402
from sides import merged  # noqa: E402
from sigdb_check import Resolver  # noqa: E402

NAME, FEATURE = 'assets/svc.reader', 'assets.content'
checks = 0


def check(ok, text):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(text)
    print('PASS ' + text, flush=True)


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--exe', action='append', default=[])
    exes = args.parse_args().exe

    src = (ROOT / 'native/services/assets/hooks.cpp').read_text()
    body = src[src.index('bool install_content_hooks('):]
    body = body[:body.index('\n}\n')]
    check(f'cst("{NAME}"' in body and body.index('feat("assets.content")') < body.index(f'cst("{NAME}"'),
          'install_content_hooks reads assets/svc.reader after assets.content\'s own check')
    check('S + 8' not in src and 'g_kfc_reader' in src[src.index('bool game_blob_find('):],
          'game_blob_find asks the accessor through the captured slot, no +8 compiled in')

    docs = {side: merged(str(ROOT / f'sigdb/symbols/{side}.json')) for side in ('server', 'client')}
    for side, doc in docs.items():
        users = sorted(n for n, f in doc['features'].items() if NAME in f.get('constants', []))
        check(users == [FEATURE], f'{side}: {NAME} is an input of {FEATURE} alone ({users})')
        pattern = doc['symbols']['assets/ContentSubmit']['find'][0]['pattern']
        check(f'49 8B 4E {{{NAME}:d8}} E8 {{assets/KfcContentMap:rel32}}' in pattern,
              f'{side}: ContentSubmit captures it from the reader it hands KfcContentMap')

    lost_done = set()
    for exe in exes:
        sha = hashlib.sha256(Path(exe).read_bytes()).hexdigest()
        side = 'client' if (ROOT / f'sigdb/builds/client/{sha}.json').exists() else 'server'
        check((ROOT / f'sigdb/builds/{side}/{sha}.json').exists(), f'{exe} has a build record ({side} {sha[:8]})')
        image, doc = Image(exe), docs[side]
        symbols, consts, features = Resolver(image, doc).run()
        tag = f'{side} {sha[:8]}'
        check(consts[NAME]['ok'] and consts[NAME]['value'] == 8 and features.get(FEATURE), f'{tag}: {NAME} = 8, {FEATURE} on')
        # ResourceInit (S in rcx -> rsi) stores the reader at the same slot: mov [rsi+d8],rdx; call
        init = symbols['assets/ResourceInit']['rva']
        stores = [m.start() for m in re.finditer(rb'\x48\x89\x56(.)\xe8', image.img[init:init + 0x400], re.S)]
        check(len(stores) == 1 and image.img[init + stores[0] + 3] == consts[NAME]['value'],
              f'{tag}: ResourceInit stores the reader at S + {consts[NAME]["value"]:#x}')
        if side in lost_done:
            continue
        lost_done.add(side)
        cut = copy.deepcopy(doc)
        for f in cut['symbols']['assets/ContentSubmit']['find']:
            f['pattern'] = f['pattern'].replace(f'{{{NAME}:d8}}', '08')
        lost = Resolver(image, cut).run()[2]
        diff = sorted(n for n in features if features[n] != lost.get(n))
        check(diff == [FEATURE], f'{tag}: without the capture exactly {FEATURE} goes off ({diff})')
    print(f'assets svc.reader sigdb: {checks} checks passed ({len(exes)} exe(s))')


if __name__ == '__main__':
    main()
