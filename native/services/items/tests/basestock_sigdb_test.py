#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""0.2.0-dev.32.3 (cstock-live step 1): the live crafting-stock overlay's sigdb rows (feature stations.stock_overlay) on
the two pinned executables, read as files and never run.

    python3 -I native/services/items/tests/basestock_sigdb_test.py --client <enshrouded.exe> --server <enshrouded_server.exe>

Checks, on both: every new row resolves once at the address the research read (out/research/rcstock/ANSWER.md), the
feature is on, the area deposit's call returns to the hooked site and calls BaseStockForPlayer, the list A collector asks
for InventoryCraftingStock, the deposit's two unchecked reads (template byte, then the override that can only switch it off)
follow the view, the code ranges basestock.cpp checks match .pdata and the pattern, the new rows capture no shared name, and
a changed byte at any site disables this feature alone (every other feature of the full composed set unchanged).
@stations/RebuildBaseStock.calls captures stations/AddToBaseStock, so the symbol resolves on that capture alone when its own
pattern does not match: @stations/AddToBaseStock.entry (since 0.2.0-dev.32.16) keeps the record layout and base count Kiln's
call relies on checked at its start; a changed byte there leaves the symbol resolved and turns off the overlay alone.
"""
import argparse
import copy
import hashlib
import json
import re
import struct
import sys
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
from peimg import Image  # noqa: E402
from sides import compose, merged  # noqa: E402
from sigdb_check import HOLE, Resolver, parse  # noqa: E402

checks = 0

FEATURE = 'stations.stock_overlay'
GUARD = 'stations.stock_overlay_guard'  # follow-up B: the area deposit's guard apart: without it removals only
OWN = ['stations/RebuildBaseStock', '@stations/RebuildBaseStock.calls', 'stations/AddToBaseStock', '@stations/AddToBaseStock.entry',
       '@stations/AddToBaseStock.fields',
       'stations/AreaDepositStockRet', '@stations/TemplateComponentMap']
# names the new rows may capture: their own (a changed build must not take a shared constant or symbol down with them)
OWN_CAPTURES = {'stations/AddToBaseStock', 'stations/deposit.view', 'stations/deposit.view_count', 'stations/registry.tpl_components'}
EXPECT = {
    'server': {'sha': 'f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2',
               'stations/RebuildBaseStock': 0x208590, 'stations/AddToBaseStock': 0x209b20, 'stations/AreaDepositStockRet': 0x1b2e7e,
               'stations/BaseStockForPlayer': 0x2081c0, 'GetTemplateComponent': 0x64fae0, 'items/ComponentMapFind': 0x64dc40,
               'GetComponent': 0x64ed50, 'collector': 0x650000, 'core': 0x1b2a70, 'trigger_call': 0x88ea1},
    'client': {'sha': '5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77',
               'stations/RebuildBaseStock': 0x46fde0, 'stations/AddToBaseStock': 0x471220, 'stations/AreaDepositStockRet': 0x4132de,
               'stations/BaseStockForPlayer': 0x46fa10, 'GetTemplateComponent': 0x9b3c50, 'items/ComponentMapFind': 0x9b1db0,
               'GetComponent': 0x9b2ec0, 'collector': 0x9b4170, 'core': 0x412ed0, 'trigger_call': 0x276ff1},
}


def check(ok, text):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(text)
    print('PASS ' + text, flush=True)


def full_doc(side):
    doc = merged(str(ROOT / f'sigdb/symbols/{side}.json'))
    for n in [n for n, d in doc.get('symbols', {}).items() if isinstance(d, dict) and 'sig' in d and 'find' not in d]:
        doc.setdefault('sigs', {})[n] = doc['symbols'].pop(n)['sig']
    return doc


def own_doc(side):
    """The new rows with the scope symbols they need, and a feature of the new names alone (fast; for the changed bytes)."""
    parts = {name: d for name, d, _ in compose(side)}
    core = json.loads((ROOT / f'sigdb/symbols/{side}.json').read_text())
    st = parts['stations.json']
    symbols = {n: st['symbols'][n] for n in OWN + ['stations/BaseStockForPlayer']}
    symbols['GetTemplateComponent'] = core['symbols']['GetTemplateComponent']
    consts = {n: st['constants'][n] for n in ('stations/deposit.view', 'stations/deposit.view_count', 'stations/registry.tpl_components')}
    return {'symbols': symbols, 'constants': consts, 'features': {'own': {'symbols': OWN, 'constants': list(consts)}}}


def unwind_covers(raw, start, size):
    """The .pdata fragments that start inside [start, start + size) are contiguous and end at start + size."""
    pe = struct.unpack_from('<I', raw, 0x3c)[0]
    section = pe + 24 + struct.unpack_from('<H', raw, pe + 20)[0]
    for n in range(struct.unpack_from('<H', raw, pe + 6)[0]):
        at = section + n * 40
        if raw[at:at + 8].rstrip(b'\0') != b'.pdata':
            continue
        length, offset = struct.unpack_from('<II', raw, at + 16)
        end = start
        for at in range(offset, offset + length - 11, 12):
            lo, hi, _ = struct.unpack_from('<III', raw, at)
            if start <= lo < start + size:
                if lo != end:
                    return False
                end = hi
        return end == start + size
    return False


def pdata_entry(raw, rva):
    """The .pdata entry (begin, end) holding rva, or None."""
    pe = struct.unpack_from('<I', raw, 0x3c)[0]
    section = pe + 24 + struct.unpack_from('<H', raw, pe + 20)[0]
    for n in range(struct.unpack_from('<H', raw, pe + 6)[0]):
        at = section + n * 40
        if raw[at:at + 8].rstrip(b'\0') != b'.pdata':
            continue
        length, offset = struct.unpack_from('<II', raw, at + 16)
        for at in range(offset, offset + length - 11, 12):
            lo, hi, _ = struct.unpack_from('<III', raw, at)
            if lo <= rva < hi:
                return lo, hi
    return None


def altered(image, at, xor=0x01):
    out = copy.copy(image)
    b = bytearray(image.img)
    b[at] ^= xor
    out.img = bytes(b)
    return out


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--client', required=True)
    args.add_argument('--server', required=True)
    args = args.parse_args()
    paths = {'server': Path(args.server), 'client': Path(args.client)}
    src = (ROOT / 'native/services/items/basestock_logic.h').read_text()
    check(not re.search(r'k(?:RebuildReach|AddReach|StockReach|DepositBefore|DepositSize)\b', src),
          'basestock_logic.h compiles in no reach or deposit range (since 0.2.0-dev.32.16 they are sigdb symbols)')
    # the lengths kiln-items checks come from the loaded image's .pdata (function_extent); the reach each must cover is
    # where the function's farthest sigdb pattern ends, a symbol of the build (since 0.2.0-dev.32.16)
    reach_of = {'stations/RebuildBaseStock': 'stations/RebuildBaseStockReach', 'stations/AddToBaseStock': 'stations/AddToBaseStockReach',
                'stations/BaseStockForPlayer': 'stations/BaseStockForPlayerReach'}
    PDATA = {'stations/RebuildBaseStock': 0x18b, 'stations/AddToBaseStock': 0x174, 'stations/BaseStockForPlayer': 0x174}
    stations = json.loads((ROOT / 'sigdb/symbols/server.d/stations.json').read_text())
    for name in OWN:
        for f in stations['symbols'][name]['find']:
            captured = {m.group(1) for m in HOLE.finditer(f['pattern'])}
            check(captured <= OWN_CAPTURES, f'{name} captures only its own names ({sorted(captured)})')
    check(not any(n in json.loads((ROOT / f'sigdb/symbols/client.d/{p}').read_text()).get('symbols', {})
                  for p in [q.name for q in (ROOT / 'sigdb/symbols/client.d').glob('*.json')] for n in OWN),
          'no client overlay replaces the rows: the client uses server.d/stations.json unchanged')
    for side in ('server', 'client'):
        e = EXPECT[side]
        raw = paths[side].read_bytes()
        check(hashlib.sha256(raw).hexdigest() == e['sha'], f'{side}: qualified identity')
        image = Image(paths[side])
        img = image.img
        rel = lambda at: at + 5 + struct.unpack_from('<i', img, at + 1)[0]  # noqa: E731
        doc = full_doc(side)
        symbols, consts, features = Resolver(image, doc).run()
        check(features[FEATURE] and features[GUARD], f'{side}: {FEATURE} and {GUARD} resolve on the full composed set')
        feats = doc['features']
        check('stations/AreaDepositStockRet' in feats[GUARD]['symbols'] and 'stations/AreaDepositStockRet' not in feats[FEATURE]['symbols']
              and 'stations/deposit.view' in feats[GUARD]['constants'] and 'stations/AddToBaseStock' in feats[FEATURE]['symbols'],
              f'{side}: the guard\'s rows are its own feature; the pass\'s (RebuildBaseStock, AddToBaseStock) the overlay\'s')
        for name in ('stations/RebuildBaseStock', 'stations/AddToBaseStock', 'stations/AreaDepositStockRet', 'stations/BaseStockForPlayer',
                     'GetTemplateComponent', 'items/ComponentMapFind', 'GetComponent'):
            check(symbols[name]['ok'] and symbols[name]['rva'] == e[name], f'{side}: {name} = {e[name]:#x}')
        for name in OWN:
            if name.startswith('@'):
                check(symbols[name]['ok'], f'{side}: {name} matches ({symbols[name]["source"]})')
        check(consts['stations/deposit.view']['value'] == 0x60 and consts['stations/deposit.view_count']['value'] == 0x68,
              f'{side}: the area deposit\'s view is rbp+0x60 {{list A, count}}')
        check(consts['stations/registry.tpl_components']['value'] == 0x30, f'{side}: the template-component map is registry+0x30')
        for name, value in (('stations/bases.count', 0x24), ('stations/bases.stride', 0x130), ('stations/stock.items', 0x30),
                            ('stations/stock.items_count', 0x38), ('items/registry.components', 0x88), ('spawn/template.components', 0x28),
                            ('spawn/record.template', 0x28), ('spawn/storage.entity_map', 0x148), ('world.storage', 0xe179c0)):
            check(consts[name]['ok'] and consts[name]['value'] == value, f'{side}: {name} = {value:#x} (the bytes the new rows pin)')
        ret, rebuild, add, stock = e['stations/AreaDepositStockRet'], e['stations/RebuildBaseStock'], e['stations/AddToBaseStock'], e['stations/BaseStockForPlayer']
        # the hooked return: the core's own BaseStockForPlayer call; the view's lea before it
        check(img[ret - 5] == 0xe8 and rel(ret - 5) == stock, f'{side}: the call before {ret:#x} is BaseStockForPlayer')
        check(img[ret - 0x60:ret - 0x5c] == bytes.fromhex('488D5560'), f'{side}: lea rdx,[rbp+0x60] (the view) starts the checked range')
        check(img[ret:ret + 3] == bytes.fromhex('4532E4'), f'{side}: the return site is xor r12b,r12b (a whole instruction for the mid hook)')
        # the unchecked reads after the view: the template byte must be true, the override can only switch it off
        check(img[ret + 0x86:ret + 0x8b] == bytes.fromhex('8038000F84'), f'{side}: {ret + 0x86:#x} cmp byte [template],0 with no null test')
        check(img[ret + 0xa2:ret + 0xb0] == bytes.fromhex('488B00803800740A807801000F84'),
              f'{side}: {ret + 0xa2:#x} the override, unchecked: set and off skips the container, else the template byte decides')
        check(img[ret + 0x26:ret + 0x2e] == bytes.fromhex('488B4D60488B4568'), f'{side}: the loop reads the view\'s list A and count')
        check(img[e['trigger_call']] == 0xe8 and rel(e['trigger_call']) == e['core'],
              f'{side}: area_deposit_trigger calls the deposit core {e["core"]:#x} (its only caller)')
        # RebuildBaseStock: list A from InventoryCraftingStock (the hash the collector is asked for), then AddToBaseStock
        hash_at = rebuild + 0x65 + struct.unpack_from('<i', img, rebuild + 0x61)[0]
        check(img[rebuild + 0x5e:rebuild + 0x61] == bytes.fromhex('448B05') and struct.unpack_from('<I', img, hash_at)[0] == 0xe41a0d1f,
              f'{side}: list A is collected for keen::ecs::InventoryCraftingStock (0xe41a0d1f)')
        check(img[rebuild + 0x8e] == 0xe8 and rel(rebuild + 0x8e) == e['collector'], f'{side}: by the archetype collector {e["collector"]:#x}')
        check(img[rebuild + 0xc1] == 0xe8 and rel(rebuild + 0xc1) == add, f'{side}: each record goes through AddToBaseStock (water 0)')
        # GetTemplateComponent's map lookup is ComponentMapFind on registry+0x30
        gtc = e['GetTemplateComponent']
        check(img[gtc + 0x1d:gtc + 0x21] == bytes.fromhex('4883C130') and img[gtc + 0x24] == 0xe8 and rel(gtc + 0x24) == e['items/ComponentMapFind'],
              f'{side}: GetTemplateComponent looks the hash up with ComponentMapFind at registry+0x30')
        # the code ranges basestock.cpp checks for foreign patches
        for fn, kname in reach_of.items():
            at = e[fn]
            reach = 0
            for n in [fn] + [x for x in stations['symbols'] if x.startswith('@' + fn + '.')]:
                for f in stations['symbols'][n]['find']:
                    if 'scope' in f and f['scope']['symbol'] != fn:
                        continue
                    rx, _, length = parse(f['pattern'])
                    m = rx.search(img, at, at + (f['scope']['size'] if 'scope' in f else length))
                    if m:
                        reach = max(reach, m.start() + length - at)
            check(symbols[kname]['ok'] and symbols[kname]['rva'] - at == reach, f'{side}: {fn}\'s patterns reach {reach:#x} ({kname})')
            check(unwind_covers(raw, at, PDATA[fn]) and PDATA[fn] >= reach,
                  f'{side}: {fn} is {PDATA[fn]:#x} bytes in .pdata, covering its patterns')
        if side == 'client':  # Unified Tweaks Live's known hook inside BaseStockForPlayer (docs/re/stations.md 10.2)
            check(stock <= 0x46fb65 < stock + PDATA['stations/BaseStockForPlayer'],
                  f'{side}: the checked range holds Unified Tweaks Live\'s site 0x46fb65')
        pattern = stations['symbols']['stations/AreaDepositStockRet']['find'][0]
        _, _, length = parse(pattern['pattern'])
        lo, hi = symbols['stations/AreaDepositStockCall'], symbols['stations/AreaDepositStockEnd']
        check(lo['ok'] and hi['ok'] and lo['rva'] == ret - pattern['offset'] and hi['rva'] == lo['rva'] + length,
              f'{side}: the deposit range (AreaDepositStockCall .. AreaDepositStockEnd) is stations/AreaDepositStockRet\'s pattern')
        frag = pdata_entry(raw, lo['rva'])
        check(frag is not None and frag[1] >= hi['rva'],
              f'{side}: the deposit range lies inside one .pdata fragment ({frag[0]:#x}..{frag[1]:#x})' if frag else f'{side}: no fragment')
        # each range symbol is an input of the one feature whose code reads it, and a lost one holds exactly that feature
        for name, owner in (('stations/RebuildBaseStockReach', FEATURE), ('stations/AddToBaseStockReach', FEATURE),
                            ('stations/BaseStockForPlayerReach', GUARD), ('stations/AreaDepositStockCall', GUARD),
                            ('stations/AreaDepositStockEnd', GUARD)):
            users = sorted(f for f, d in feats.items() if name in d.get('symbols', []))
            check(users == [owner], f'{side}: {name} is an input of {owner} alone ({users})')
            if side == 'server':
                cut = full_doc(side)
                del cut['symbols'][name]
                lost = Resolver(image, cut).run()[2]
                diff = sorted(n for n in features if features[n] != lost.get(n))
                check(diff == [owner], f'{side}: without {name} only {owner} goes off ({diff})')
        # a changed byte at any site disables the new rows (the fast subset)
        od = own_doc(side)
        check(Resolver(image, od).run()[2]['own'], f'{side}: the new rows resolve alone')
        for at, what in ((ret - 5, 'the deposit\'s call'), (ret + 0x29, 'the view\'s read'), (rebuild + 0xb0, 'RebuildBaseStock\'s add loop'),
                         (add + 0x101, 'AddToBaseStock\'s list A select'), (add + 0x3f, 'AddToBaseStock\'s base count'),
                         (rebuild + 0x1f, 'RebuildBaseStock\'s count reset'), (gtc + 0x1e, 'GetTemplateComponent\'s map lookup')):
            check(not Resolver(altered(image, at), od).run()[2]['own'], f'{side}: a changed byte at {at:#x} ({what}) disables the rows')
        if side == 'server':
            # AddToBaseStock's start changed (its base count, a byte of the record Kiln builds for the call): its own pattern
            # misses, the call capture still resolves it, @stations/AddToBaseStock.entry takes the overlay alone off
            entry_syms, _, entry = Resolver(altered(image, add + 0x3f), full_doc(side)).run()
            check(entry_syms['stations/AddToBaseStock']['ok'] and entry_syms['stations/AddToBaseStock']['rva'] == add and
                  entry_syms['stations/AddToBaseStock']['source'].startswith('captured by'),
                  f'{side}: a changed byte at {add + 0x3f:#x} leaves AddToBaseStock resolved on its capture '
                  f'({entry_syms["stations/AddToBaseStock"].get("source")})')
            diff = sorted(n for n in features if features[n] != entry.get(n))
            check(diff == [FEATURE], f'{side}: AddToBaseStock\'s base count changed: only {FEATURE} goes off ({diff})')
            cut = full_doc(side)
            del cut['symbols']['@stations/AddToBaseStock.entry']
            diff = sorted(n for n, v in Resolver(image, cut).run()[2].items() if v != features.get(n))
            check(diff == [FEATURE], f'{side}: without @stations/AddToBaseStock.entry only {FEATURE} goes off ({diff})')
            # a changed build disables only what it touches: the deposit's call changed takes the guard alone (removals keep
            # working); AddToBaseStock and RebuildBaseStock changed take the overlay alone; every other feature as before
            guardless = Resolver(altered(image, ret - 5), full_doc(side)).run()[2]
            diff = sorted(n for n in features if features[n] != guardless.get(n))
            check(diff == [GUARD], f'{side}: the deposit\'s call changed: only {GUARD} goes off ({diff})')
            changed = altered(altered(image, add + 0x101), rebuild + 0xc1)
            other = Resolver(changed, full_doc(side)).run()[2]
            diff = sorted(n for n in features if features[n] != other.get(n))
            check(diff == [FEATURE], f'{side}: AddToBaseStock and RebuildBaseStock changed: only {FEATURE} goes off ({diff})')
    print(f'basestock sigdb: {checks} passed, 0 failed')


if __name__ == '__main__':
    main()
