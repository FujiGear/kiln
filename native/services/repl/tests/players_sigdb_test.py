#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""0.2.0-dev.32.14 (pr-s5-hooks): the player table kiln.repl reads for a player socket's peer comes from the build (sigdb
@repl/ServerReceiveFn.players: repl/players.table, stride_shift, sockets, slot_mask, captured where ServerReceive's player
loop finds a player's sockets) instead of kPlayerTableOffset/kPlayerEntryStride/kPlayerSocketsOffset/kPlayerSlotMask in
messages.cpp. Read as files, never run.

    python3 -I native/services/repl/tests/players_sigdb_test.py [--exe <enshrouded.exe | enshrouded_server.exe>] ...

Checks: messages.cpp asks sigdb for all four and compiles none in; they are no feature's input on either side (without
them kiln.repl leaves the player peers unknown, nothing else); on every exe given the probe lies in ServerReceiveFn and
captures the old values (table +0x10, 1 << 5 byte entries, sockets +0x10, slot mask 0x3f), and losing the probe changes
no feature and no other symbol or constant.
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

PROBE, FN = '@repl/ServerReceiveFn.players', 'repl/ServerReceiveFn'
EXPECTED = {'repl/players.table': 0x10, 'repl/players.stride_shift': 5, 'repl/players.sockets': 0x10,
            'repl/players.slot_mask': 0x3f}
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

    src = (ROOT / 'native/services/repl/messages.cpp').read_text()
    check(all(f'cst("{name}"' in src for name in EXPECTED), 'messages_start reads repl/players.* from sigdb')
    check(not any(k in src for k in ('kPlayerTableOffset', 'kPlayerEntryStride', 'kPlayerSocketsOffset', 'kPlayerSlotMask')),
          'messages.cpp compiles in no player table layout')
    check('msg::player_table_ok(' in src, 'the captured layout is checked before the player peers use it')

    docs = {side: merged(str(ROOT / f'sigdb/symbols/{side}.json')) for side in ('server', 'client')}
    for side, doc in docs.items():
        users = sorted(n for n, f in doc['features'].items()
                       if PROBE in f.get('symbols', []) or set(EXPECTED) & set(f.get('constants', [])))
        check(users == [], f'{side}: {PROBE} and its constants are no feature\'s input ({users})')
        find = doc['symbols'][PROBE]['find']
        check(len(find) == 1 and find[0]['scope']['symbol'] == FN and all(f'{{{n}:d8}}' in find[0]['pattern'] for n in EXPECTED),
              f'{side}: the probe captures all four inside {FN}')

    lost_done = set()
    for exe in exes:
        sha = hashlib.sha256(Path(exe).read_bytes()).hexdigest()
        side = 'client' if (ROOT / f'sigdb/builds/client/{sha}.json').exists() else 'server'
        check((ROOT / f'sigdb/builds/{side}/{sha}.json').exists(), f'{exe} has a build record ({side} {sha[:8]})')
        image, doc = Image(exe), docs[side]
        symbols, consts, features = Resolver(image, doc).run()
        tag = f'{side} {sha[:8]}'
        got = {n: consts[n]['value'] if consts[n]['ok'] else None for n in EXPECTED}
        check(got == EXPECTED, f'{tag}: the player table is {got}')
        # the loop's instructions once in ServerReceiveFn's first 4096 bytes, their displacements the captured values
        fn, pattern = symbols[FN]['rva'], doc['symbols'][PROBE]['find'][0]['pattern']
        names = re.findall(r'\{([^}:]+):d8\}', pattern)
        rx = b''.join(b'(.)' if t == '{}' else b'.' if t == '??' else re.escape(bytes([int(t, 16)]))
                      for t in re.sub(r'\{[^}]+\}', '{}', pattern).split())
        found = list(re.finditer(rx, image.img[fn:fn + 4096], re.S))
        held = [{n: int.from_bytes(m.group(i + 1), 'little', signed=True) for i, n in enumerate(names)} for m in found]
        check(symbols[PROBE]['ok'] and len(found) == 1 and held[0] == EXPECTED,
              f'{tag}: the player loop once in ServerReceiveFn ({fn:#x} + {found[0].start() if found else -1:#x}), the same values')
        if side in lost_done:
            continue
        lost_done.add(side)
        cut = copy.deepcopy(doc)
        for f in cut['symbols'][PROBE]['find']:
            f['pattern'] = f['pattern'].replace('41 39 38 75', '41 39 39 75')  # cmp [r9],edi: no such loop
        l_symbols, l_consts, l_features = Resolver(image, cut).run()
        check(not l_symbols[PROBE]['ok'] and not any(l_consts[n]['ok'] for n in EXPECTED), f'{tag}: the cut probe is lost')
        feats = sorted(n for n in features if features[n] != l_features.get(n))
        syms = sorted(n for n in symbols if n != PROBE and symbols[n]['ok'] != l_symbols[n]['ok'])
        cons = sorted(n for n in consts if n not in EXPECTED and consts[n]['ok'] != l_consts[n]['ok'])
        check(feats == [] and syms == [] and cons == [], f'{tag}: without it no feature, symbol or other constant changes '
              f'({feats} {syms} {cons})')
    print(f'repl players sigdb: {checks} checks passed ({len(exes)} exe(s))')


if __name__ == '__main__':
    main()
