#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""0.2.0-dev.32.16 (pr-s5-hooks): the code kiln.items checks before it hooks the dye and gear-option sites is the sites'
sigdb patterns, closed by end symbols, instead of byte arrays compiled into dyes.cpp and item_info.h. Read as files, never run.

    python3 -I native/services/items/tests/checked_code_sigdb_test.py --exe <enshrouded.exe> --exe <enshrouded_server.exe> ...

Checks: the sources compile in no expected bytes; each checked symbol has one strategy whose pattern holds, without a
wildcard, the bytes the old check compared; on every exe given, each end symbol closes exactly the old checked length
(PaletteBuild 13, RowCount 3, DetailCount 7, PideSpawn 35) and the file bytes are the old ones; each end symbol is an input
only of the features whose code reads it, and on the first exe of each side a lost one turns off exactly those features.
items/InventoryRemoveItems also resolves on dyes/TintPayRet's rel32 capture alone, so its 15 checked entry bytes are a probe
scoped to its start (@dyes/TintPayEntry): on the first exe of each side a changed entry byte leaves the symbol resolved (on
the capture) and turns off exactly crafting.dye_sources, as the old byte check did.
"""
import copy
import argparse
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

checks = 0

# the bytes dyes.cpp compared with read_original before 0.2.0-dev.32.16 (dyes/TintAction 15, items/InventoryRemoveItems 15,
# PaletteGrid 14, PaletteBuild 13, RowCount 3, DetailCount 7) and item_info.h's pide_spawn_code (35, with captured holes)
DYE_BYTES = {
    'dyes/TintAction': '48 89 5C 24 18 48 89 74 24 20 55 41 56 41 57',
    'items/InventoryRemoveItems': '48 89 5C 24 08 48 89 74 24 18 48 89 7C 24 20',
    'dyes/client.PaletteGrid': '40 55 56 57 41 56 48 8D AC 24 18 F7 FF FF',
    'dyes/client.PaletteBuild': '40 55 53 57 41 54 41 56 48 8D 6C 24 C9',
    'dyes/client.RowCount': '89 43 10',
    'dyes/client.DetailCount': 'C7 45 E8 01 00 00 00',
}
PIDE = ('48 8B 4D {items/pide.list:d8} 48 8D 97 {items/item.pid_entity:d32} 48 89 8D 80 00 00 00 45 8B CC 48 8B 4D '
        '{items/pide.count:d8} 44 8B C3 48 89 8D 88 00 00 00')
# a probe of checked bytes at a symbol that a rel32 capture can resolve without its own pattern:
# (the symbol, its checked bytes, the features whose code relies on them)
ENTRY_PROBES = {
    '@dyes/TintPayEntry': ('items/InventoryRemoveItems', DYE_BYTES['items/InventoryRemoveItems'], ['crafting.dye_sources']),
}
# end symbol: (start symbol, length, the features whose code reads it)
ENDS = {
    'dyes/client.PaletteBuildEnd': ('dyes/client.PaletteBuild', 13, ['crafting.dye_ui']),
    'dyes/client.RowCountEnd': ('dyes/client.RowCount', 3, ['crafting.dye_ui']),
    'dyes/client.DetailCountEnd': ('dyes/client.DetailCount', 7, ['crafting.dye_ui']),
    'items/PideSpawnEnd': ('items/PideSpawn', 35, ['gems.sockets', 'items.pide_options']),
}


def check(ok, text):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(text)
    print('PASS ' + text, flush=True)


def at_offset(find, want):
    """The strategy's pattern, from the symbol's own address on, starts with want (no wildcard in that span)."""
    parts = find['pattern'].split()
    lead = parts[find.get('offset', 0):][:len(want.split())]
    return ' '.join(lead).upper() == want.upper()


def altered(image, at, xor=0x01):
    out = copy.copy(image)
    b = bytearray(image.img)
    b[at] ^= xor
    out.img = bytes(b)
    return out


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--exe', action='append', default=[])
    exes = args.parse_args().exe

    dyes = (ROOT / 'native/services/items/dyes.cpp').read_text()
    check('read_original' not in dyes and not re.search(r'uint8_t \w+\[\]', dyes), 'dyes.cpp compiles in no expected code bytes')
    pide = (ROOT / 'native/services/items/pide.cpp').read_text()
    info = (ROOT / 'native/services/items/item_info.h').read_text()
    check('pide_spawn_code' not in info + pide and '"items/PideSpawnEnd"' in pide,
          'pide.cpp checks [items/PideSpawn, items/PideSpawnEnd), item_info.h compiles in no spawn code')
    check('"dyes/client.PaletteBuildEnd"' in dyes and '"dyes/client.RowCountEnd"' in dyes and '"dyes/client.DetailCountEnd"' in dyes,
          'dyes.cpp resolves the three end symbols')

    docs = {side: merged(str(ROOT / f'sigdb/symbols/{side}.json')) for side in ('server', 'client')}
    for side, doc in docs.items():
        for name, want in DYE_BYTES.items():
            if name not in doc['symbols']:
                continue
            finds = doc['symbols'][name]['find']
            check(len(finds) == 1 and at_offset(finds[0], want), f'{side}: {name}\'s one pattern holds the checked bytes {want}')
        finds = doc['symbols']['items/PideSpawn']['find']
        check(len(finds) == 1 and finds[0]['pattern'] == PIDE, f'{side}: items/PideSpawn\'s one pattern is the whole checked spawn code')
        for name, (start, want, owners) in ENTRY_PROBES.items():
            f = doc['symbols'][name]['find']
            check(len(f) == 1 and f[0]['scope'] == {'symbol': start, 'size': len(want.split())} and f[0]['pattern'] == want
                  and 'offset' not in f[0], f'{side}: {name} is {start}\'s checked entry bytes {want}, scoped to its start')
            users = sorted(n for n, d in doc['features'].items() if name in d.get('symbols', []))
            check(users == owners, f'{side}: {name} is an input of {", ".join(owners)} alone ({users})')
        for name, (start, length, owners) in ENDS.items():
            if name not in doc['symbols']:
                continue
            f = doc['symbols'][name]['find']
            check(len(f) == 1 and f[0]['scope'] == {'symbol': start, 'size': length} and f[0]['offset'] == len(f[0]['pattern'].split()),
                  f'{side}: {name} is where its pattern ends, inside the {length} bytes from {start}')
            users = sorted(n for n, d in doc['features'].items() if name in d.get('symbols', []))
            check(users == owners, f'{side}: {name} is an input of {", ".join(owners)} alone ({users})')

    lost_done = set()
    for exe in exes:
        sha = hashlib.sha256(Path(exe).read_bytes()).hexdigest()
        side = 'client' if (ROOT / f'sigdb/builds/client/{sha}.json').exists() else 'server'
        check((ROOT / f'sigdb/builds/{side}/{sha}.json').exists(), f'{exe} has a build record ({side} {sha[:8]})')
        image = Image(exe)
        doc = docs[side]
        symbols, _, features = Resolver(image, doc).run()
        tag = f'{side} {sha[:8]}'
        for name, want in DYE_BYTES.items():
            if name in doc['symbols']:
                at = symbols[name]['rva']
                check(symbols[name]['ok'] and image.img[at:at + len(want.split())] == bytes.fromhex(want), f'{tag}: {name} is {want}')
        for name, (start, want, owners) in ENTRY_PROBES.items():
            # a probe has no address of its own: its pattern fills the whole scope, so a match is at the symbol's start
            check(symbols[name]['ok'] and symbols[start]['ok'], f'{tag}: {name} matches at {start}\'s start')
            if (side, name) in lost_done:
                continue
            lost_done.add((side, name))
            cut = {**doc, 'symbols': {n: d for n, d in doc['symbols'].items() if n != name}}
            lost = Resolver(image, cut).run()[2]
            diff = sorted(n for n in features if features[n] != lost.get(n))
            check(diff == owners, f'{tag}: without {name} exactly {", ".join(owners)} go off ({diff})')
            # a build whose entry bytes changed: the symbol's own pattern does not match, the capture still resolves it,
            # and the probe keeps the hook out as the old byte check did
            at = symbols[start]['rva']
            moved_syms, _, moved = Resolver(altered(image, at + 2), doc).run()
            check(moved_syms[start]['ok'] and moved_syms[start]['rva'] == at and moved_syms[start]['source'].startswith('captured by'),
                  f'{tag}: a changed entry byte at {start} leaves it resolved on its capture ({moved_syms[start].get("source")})')
            diff = sorted(n for n in features if features[n] != moved.get(n))
            check(diff == owners, f'{tag}: a changed entry byte at {start} turns off exactly {", ".join(owners)} ({diff})')
        for name, (start, length, owners) in ENDS.items():
            if name not in doc['symbols']:
                continue
            check(symbols[name]['ok'] and symbols[start]['ok'] and symbols[name]['rva'] - symbols[start]['rva'] == length,
                  f'{tag}: {name} - {start} = {length}')
            check(all(features.get(o) for o in owners), f'{tag}: {", ".join(owners)} on')
            if (side, name) in lost_done:
                continue
            lost_done.add((side, name))
            cut = {**doc, 'symbols': {n: d for n, d in doc['symbols'].items() if n != name}}
            lost = Resolver(image, cut).run()[2]
            diff = sorted(n for n in features if features[n] != lost.get(n))
            check(diff == owners, f'{tag}: without {name} exactly {", ".join(owners)} go off ({diff})')
    print(f'checked code sigdb: {checks} checks passed ({len(exes)} exe(s))')


if __name__ == '__main__':
    main()
