#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gems.craft and gems.payers (sigdb server.d/gems-forge.json, which the client composes) on static copies of the
pinned client (26430625, 5d9ef2f1), the dedicated server 26430253 (f0d824be) and, when given, the dedicated server
27054986 (d6037fd6): the files are read, never run.

What it pins, per build: the handler (gems/GemAction) and its cost calls (gems/SlotCostCall, UnslotCostCall,
UpgradeCostCall, RecycleYieldCall: one strategy per build shape), the iterator's size (gems/iter.size) and its
ShroudForge accessor (gems/iter.forge_tpl), which kiln-items checks the layout it finds by name in equipment_actions'
declaration against (both follow from the declaration's counts: the program catalog sigdb/programs/<side>/<sha>.json,
or the one --catalog names), and the payment sites gems.payers' mid hooks sit on: three calls of gems/PayMaterial on
26430253 and the client; on 27054986 gems/PaySlot, PayUnslot and PayUpgrade all name the one rules/InventoryPay call
of the helper every branch pays through (gems/PayLines), whose one 24-byte cost line (item +0x10, count +0x14) the
pattern's literal stores pin. A changed byte at that call turns gems.payers off there and nowhere else."""
import argparse
import copy
import hashlib
import json
from pathlib import Path
import struct
import sys
sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
from peimg import Image  # noqa: E402
from sides import compose  # noqa: E402
from sigdb_check import Resolver  # noqa: E402

checks = 0
CLIENT = '5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77'
SERVER = 'f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2'
SERVER_NEW = 'd6037fd60049a7f4a596f8d5015441e27ffa8d607893ed57231d8cb1c08a3605'


def check(ok, text):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(text)
    print('PASS ' + text, flush=True)


def doc_for(side):
    """gems-forge.json as the side composes it, with the features cut to the names the file itself defines or captures
    (the item transaction's symbols are items.json's, checked by its own tests)."""
    parts = {name: doc for name, doc, _ in compose(side)}
    gems = copy.deepcopy(parts['gems-forge.json'])
    own = lambda n: n.startswith('gems/') or n.startswith('@gems/')  # noqa: E731
    feats = {name: {'symbols': [n for n in f.get('symbols', []) if own(n) and n != 'gems/PayMaterial'],
                    'constants': f.get('constants', [])}
             for name, f in gems['features'].items() if name in ('gems.craft', 'gems.payers')}
    return {'symbols': gems['symbols'], 'constants': gems['constants'], 'features': feats}


def call_target(image, at):
    """The target of the E8 call at RVA `at` (None when it is no call)."""
    if image.img[at] != 0xE8:
        return None
    return at + 5 + struct.unpack_from('<i', image.img, at + 1)[0]


def catalog_counts(path):
    """equipment_actions' declaration in a program catalog -> (forge accessor offset, iterator bytes) by the engine's
    layout: [0] ctx, read, write (6 qwords each), singletons, other_tpl, other_read/write, events (counts decide both)."""
    doc = json.loads(Path(path).read_text())
    prog = next(p for p in doc['programs'] if p['name'] == 'equipment_actions')
    n = {k: len(v) for k, v in prog['lists'].items()}
    before_tpl = 1 + n.get('tpl', 0) + n.get('tpl_opt', 0) + n.get('read', 0) + n.get('read_opt', 0) + \
        6 * (n.get('write', 0) + n.get('write_opt', 0)) + n.get('sys_read', 0) + n.get('sys_write', 0)
    total = before_tpl + n.get('other_tpl', 0) + n.get('other_read', 0) + n.get('other_write', 0) + \
        n.get('other_write_unser', 0) + n.get('events_in', 0) + n.get('events_out', 0)
    return before_tpl * 8, total * 8, prog['lists']


def resolve(image, side):
    return Resolver(image, doc_for(side)).run()


def build(name, image, side, expect, catalog):
    found, consts, features = resolve(image, side)
    check(features['gems.craft'], f'{name}: gems.craft resolves')
    check(features['gems.payers'], f'{name}: gems.payers resolves')
    for sym, rva in expect['symbols'].items():
        check(found.get(sym, {}).get('ok') and found[sym]['rva'] == rva, f'{name}: {sym} = {rva:#x}')
    check(consts['gems/iter.size']['value'] == expect['iter'], f'{name}: the handler\'s iterator is {expect["iter"]:#x} bytes')
    check(consts['gems/iter.forge_tpl']['value'] == expect['forge'],
          f'{name}: the handler reads the ShroudForge accessor at +{expect["forge"]:#x}')
    for c, v in (('gems/input.weapon', 0x260), ('gems/input.source', 0x264), ('gems/input.material', 0x270),
                 ('gems/input.version', 0x274), ('gems/input.action', 0x278), ('gems/consumed.version', 0x98),
                 ('gems/forge.allow_all', 0x20), ('gems/forge.max_level', 0x24), ('gems/forge.cost_modifier', 0x28),
                 ('gems/attr.level', 0x724bf568), ('gems/attr.level_cap', 0x638a979a), ('gems/multiplier.key', 0xff88b470)):
        check(consts[c].get('ok') and consts[c]['value'] == v, f'{name}: {c} = {v:#x}')
    if catalog and Path(catalog).is_file():
        forge, size, lists = catalog_counts(catalog)
        check(forge == expect['forge'] and size == expect['iter'],
              f'{name}: equipment_actions\' declaration gives the same size and ShroudForge offset '
              f'({len(lists.get("read", []))} read, {len(lists.get("sys_read", []))} singletons read)')
    else:
        print(f'SKIP {name}: no program catalog for this exe (sigdb/programs or --catalog)')
    pays = [found[n]['rva'] for n in ('gems/PaySlot', 'gems/PayUnslot', 'gems/PayUpgrade')]
    if expect['kind'] == 'material':
        pay_fn = found['gems/PayMaterial']['rva']
        check(len(set(pays)) == 3 and all(call_target(image, p) == pay_fn for p in pays),
              f'{name}: the three payments are three calls of gems/PayMaterial ({pay_fn:#x})')
    else:
        helper = found['gems/PayLines']['rva']
        pay = expect['inventory_pay']  # rules.json's rules/InventoryPay (this file does not capture it)
        check(len(set(pays)) == 1 and call_target(image, pays[0]) == pay and helper < pays[0] < helper + 0xC4,
              f'{name}: the three payments are the helper ({helper:#x})\'s one call of rules/InventoryPay ({pay:#x})')
        for cost in ('gems/SlotCostCall', 'gems/UnslotCostCall'):
            at = found[cost]['rva']
            check(call_target(image, at + 0x1a) == helper, f'{name}: {cost} is followed by the payment helper\'s call')
        # one changed literal at the call (the line's count store, rsp+0x54 -> rsp+0x58): gems.payers off, gems.craft on
        raw = bytearray(image.img)
        at = pays[0] - 55 + 5
        check(raw[at:at + 4] == bytes.fromhex('89442454'), f'{name}: the line\'s count is stored at rsp+0x54 (line +0x14)')
        raw[at + 3] = 0x58
        patched = copy.copy(image)
        patched.img = bytes(raw)
        _, _, f2 = resolve(patched, side)
        check(not f2['gems.payers'] and f2['gems.craft'], f'{name}: a changed line store turns gems.payers off, gems.craft stays')
    # a changed cost call turns gems.craft off
    raw = bytearray(image.img)
    at = found['gems/RecycleYieldCall']['rva']
    raw[at] = 0xE9
    patched = copy.copy(image)
    patched.img = bytes(raw)
    _, _, f3 = resolve(patched, side)
    check(not f3['gems.craft'], f'{name}: a changed Recycle yield call turns gems.craft off')


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--client', required=True)
    args.add_argument('--server', required=True)
    args.add_argument('--server-new', help='a static copy of server 27054986 (d6037fd6); skipped when absent')
    args.add_argument('--catalog', help='the program catalog of server 27054986 (tools/typegen/catalog.py dump)')
    args = args.parse_args()
    client, server = Path(args.client), Path(args.server)
    check(hashlib.sha256(client.read_bytes()).hexdigest() == CLIENT, 'qualified client identity (26430625)')
    check(hashlib.sha256(server.read_bytes()).hexdigest() == SERVER, 'qualified dedicated identity (26430253)')
    programs = ROOT / 'sigdb' / 'programs'
    build('server 26430253', Image(server), 'server', {
        'symbols': {'gems/GemAction': 0x144bb0, 'gems/PaySlot': 0x14544b, 'gems/PayUnslot': 0x145332, 'gems/PayUpgrade': 0x1451bf,
                    'gems/SlotCostCall': 0x14541b, 'gems/UnslotCostCall': 0x145302, 'gems/UpgradeCostCall': 0x145189,
                    'gems/RecycleYieldCall': 0x145059, 'gems/RecycleGive': 0x1450cb, 'gems/UnslotMoveCall': 0x145392,
                    'gems/PayMaterial': 0x1b0d60},
        'iter': 0xf0, 'forge': 0x98, 'kind': 'material'}, programs / 'server' / f'{SERVER}.json')
    build('client 26430625', Image(client), 'client', {
        'symbols': {'gems/GemAction': 0x385880, 'gems/PaySlot': 0x386142, 'gems/PayUnslot': 0x386029, 'gems/PayUpgrade': 0x385eb6,
                    'gems/SlotCostCall': 0x386112, 'gems/UnslotCostCall': 0x385ff9, 'gems/UpgradeCostCall': 0x385e80,
                    'gems/RecycleYieldCall': 0x385d53, 'gems/RecycleGive': 0x385dc2, 'gems/UnslotMoveCall': 0x386089,
                    'gems/PayMaterial': 0x411330},
        'iter': 0xf0, 'forge': 0x98, 'kind': 'material'}, programs / 'client' / f'{CLIENT}.json')
    if args.server_new:
        new = Path(args.server_new)
        check(hashlib.sha256(new.read_bytes()).hexdigest() == SERVER_NEW, 'qualified dedicated identity (27054986)')
        catalog = args.catalog or programs / 'server' / f'{SERVER_NEW}.json'
        build('server 27054986', Image(new), 'server', {
            'symbols': {'gems/GemAction': 0x1474a0, 'gems/PaySlot': 0x1493ec, 'gems/PayUnslot': 0x1493ec,
                        'gems/PayUpgrade': 0x1493ec, 'gems/PayLines': 0x149360,
                        'gems/SlotCostCall': 0x147d22, 'gems/UnslotCostCall': 0x147c29, 'gems/UpgradeCostCall': 0x147ad3,
                        'gems/RecycleYieldCall': 0x1479a0, 'gems/RecycleGive': 0x147a12, 'gems/UnslotMoveCall': 0x147c96},
            'iter': 0x100, 'forge': 0xa8, 'kind': 'lines', 'inventory_pay': 0x19d000}, catalog)
    else:
        print('SKIP server 27054986: supply --server-new with a static copy of d6037fd6')
    print(f'PASSED: {checks} checks')


if __name__ == '__main__':
    main()
