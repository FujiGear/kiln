#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""respec-apis (0.2.0-dev.32.11): qualify respec/FreeSkills (sigdb server.d/respec-sources.json, '@respec/FreeSkills.call';
client.d extends it) on static copies of game executables: the files are read, never run. Any number of exes may be given;
each must resolve the probe once, and the call it captures must be the one whose negation player_skilltree passes as
skills/Reset's pay flag (call; xor al,1; lea rcx,[rsp+0x40]; movzx edx,al; call skills/Reset, where skills/Reset is the
respec payer's first caller). What the function answers is the game's business and is not pinned here."""
import argparse
import copy
from pathlib import Path
import struct
import sys
sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
from peimg import Image
from sides import compose
from sigdb_check import Resolver

checks = 0


def check(ok, text):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(text)
    print('PASS ' + text, flush=True)


def rel(raw, at):
    return at + 5 + struct.unpack_from('<i', raw, at + 1)[0]


def doc_for(side):
    respec = {n: doc for n, doc, _ in compose(side)}['respec-sources.json']
    symbols = {k: copy.deepcopy(v) for k, v in respec['symbols'].items() if k in ('respec/Payer', '@respec/FreeSkills.call')}
    return {'symbols': symbols, 'constants': {}, 'features': {}}


def callers(image, target):
    t, va = image.text, image.text_va
    out = []
    i = t.find(b'\xe8')
    while i != -1:
        if i + 5 <= len(t) and va + i + 5 + struct.unpack_from('<i', t, i + 1)[0] == target:
            out.append(va + i)
        i = t.find(b'\xe8', i + 1)
    return out


def function_start(raw, at):
    # the int3 padding before a function: the first byte after a run of 0xCC
    i = at
    while i > 0 and raw[i - 1] != 0xCC:
        i -= 1
    return i


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--client', action='append', default=[])
    args.add_argument('--server', action='append', default=[])
    args = args.parse_args()
    if not args.client and not args.server:
        print('SKIP respec/FreeSkills: supply --client / --server static copies')
        return 0
    for side, paths in (('client', args.client), ('server', args.server)):
        for path in paths:
            image = Image(Path(path))
            raw = image.img
            found, _, _ = Resolver(image, doc_for(side)).run()
            free = found.get('respec/FreeSkills', {})
            check(free.get('ok', False), f'{side} {path}: respec/FreeSkills resolves ({free.get("source", free.get("error"))})')
            target = free['rva']
            sites = [va for va in callers(image, target) if raw[va + 5:va + 7] == b'\x34\x01']
            check(len(sites) == 1, f'{side}: one call of {target:#x} followed by xor al,1 ({[hex(s) for s in sites]})')
            site = sites[0]
            check(raw[site + 5:site + 0xf] == bytes.fromhex('3401488D4C24400FB6D0') and raw[site + 0xf] == 0xE8,
                  f'{side}: xor al,1; lea rcx,[rsp+0x40]; movzx edx,al; call after it')
            reset = rel(raw, site + 0xf)
            payer = found['respec/Payer']['rva']
            payer_callers = sorted(callers(image, payer))
            check(len(payer_callers) == 2 and function_start(raw, payer_callers[0]) == reset,
                  f'{side}: the next call is skills/Reset ({reset:#x}), the respec payer\'s first caller')
            call = payer_callers[0]
            check(raw[call - 6:call] == bytes.fromhex('0FB7D0488BCB'),
                  f'{side}: skills/Reset narrows PointsSpent to u16 (movzx edx,ax) before calling the payer')
            check(function_start(raw, target) == target, f'{side}: respec/FreeSkills ({target:#x}) is a function entry')
            print(f'INFO {side} {path}: call at {site:#x} -> respec/FreeSkills {target:#x}, skills/Reset {reset:#x}; '
                  f'first bytes {raw[target:target + 4].hex()}')
    print(f'respec_price_sigdb_test: {checks} checks passed')
    return 0


if __name__ == '__main__':
    sys.exit(main())
