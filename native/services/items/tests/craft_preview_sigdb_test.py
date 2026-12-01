#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""#132: qualify the client-only, always-rolled-back craft call and its status/material branches on static copies."""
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


def unwind_covers(path, start, size):
    """Include all split runtime-function fragments, not merely the first prologue's pdata entry."""
    raw = path.read_bytes()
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


# Per client build (picked by the exe's sha256): the places these checks read. Client 27054636 has the same callee code
# as 26430625 (RecipeApply, RecipePayAlt, InventoryPay, PayMaterial, the reads and the rollback: equal instruction for
# instruction but for relocations); its crafting query moved inside the player-UI update.
B = {
    '5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77': dict(  # client 26430625
        preview=[0x2be03f, 0x3f8f30, 0x418150, 0x3f8fec, 0x3f89e0], apply_call=0x2be03a, rollback_call=0x2be048,
        after_apply=bytes.fromhex('488D8D809C00008BF8'), pay_material=0x411330, status4=0x2be854, status1=0x2bea65,
        handler=0xd13120, reads=[0x411360, 0x416400, 0x41154b, 0x411474, 0x46fa10, 0x418150], descriptor=0x2bd88b,
        workshop=0x2bdda4, mode0=0x2bdcec, mode2=0x2bdd01,
        alt=[0x3f9700, 0x3f9777, 0x3f97d4, 0x4709a0, 0x3f98a3], short_line=0xeb3ab0),
    '9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c': dict(  # client 27054636
        preview=[0x2c0e79, 0x3fe210, 0x41d300, 0x3fe2cc, 0x3fdcc0], apply_call=0x2c0e74, rollback_call=0x2c0e82,
        after_apply=bytes.fromhex('488D8DA09C00008BF8'), pay_material=0x4164e0, status4=0x2c1679, status1=0x2c1883,
        handler=0xd2add0, reads=[0x416510, 0x41b5b0, 0x4166fb, 0x416624, 0x4755e0, 0x41d300], descriptor=0x2c0765,
        workshop=0x2c0be5, mode0=0x2c0b2d, mode2=0x2c0b42,
        alt=[0x3fe9e0, 0x3fea57, 0x3feab4, 0x476570, 0x3feb83], short_line=0xed3900),
}


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--client', required=True)
    args.add_argument('--server', required=True)
    args = args.parse_args()
    client = Path(args.client)
    server = Path(args.server)
    sha = hashlib.sha256(client.read_bytes()).hexdigest()
    check(sha in B, 'qualified client identity (26430625 or 27054636)')
    bv = B[sha]
    check(hashlib.sha256(server.read_bytes()).hexdigest() ==
          'f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2', 'qualified dedicated identity')
    parts = {name: doc for name, doc, _ in compose('client')}
    entry = 'stations/client.CraftPreviewReturn'
    symbols = {entry: parts['stations-craft-ui.json']['symbols'][entry]}
    for name in ['rules/RecipePaid', 'rules/client.CraftableAmount']:
        symbols[name] = parts['rules.json']['symbols'][name]
    names = [entry, 'items/RecipeApply', 'items/InventoryRollback', 'rules/RecipePaid', 'rules/InventoryPay']
    doc = {'symbols': symbols, 'features': {'preview': {'symbols': names}}}
    c = Image(client)
    s = Image(server)
    found, _, features = Resolver(c, doc).run()
    check(features['preview'], 'complete scoped client preview resolves')
    for name, rva in zip(names, bv['preview']):
        check(found[name]['rva'] == rva, f'{name} = {rva:#x}')
    check(not Resolver(s, doc).run()[2]['preview'], 'client dry-run feature absent on dedicated executable')
    raw = c.img
    rel = lambda at: at + 5 + struct.unpack_from('<i', raw, at + 1)[0]
    apply_fn, rollback_fn, pay_fn = bv['preview'][1], bv['preview'][2], bv['preview'][4]
    check(rel(bv['apply_call']) == apply_fn and rel(bv['rollback_call']) == rollback_fn,
          'exact craft query calls RecipeApply then rollback')
    check(raw[bv['preview'][0]:bv['rollback_call']] == bv['after_apply'],
          'rollback is unconditional and the recipe result is preserved')
    check(raw[bv['pay_material']:bv['pay_material'] + 6] == bytes.fromhex('40534883EC30'),
          'observed PayMaterial is the native per-item wrapper')
    check(raw[pay_fn + 0x262:pay_fn + 0x269] == bytes.fromhex('B804000000EB02'),
          'client InventoryPay exhausted-material branch returns 4')
    check(s.img[0x199ee2:0x199ee9] == bytes.fromhex('B804000000EB02'),
          'dedicated InventoryPay has the corresponding material-only return 4')
    check(raw[apply_fn + 0x38:apply_fn + 0x3d] == bytes.fromhex('B804000000') and
          s.img[0x19a208:0x19a20d] == bytes.fromhex('B804000000'),
          'separate pre-payment eligibility failures also return 4: never raise the final status blindly')
    check(raw[bv['status4']:bv['status4'] + 7] == bytes.fromhex('C7040F04000000'), 'material failure is cached as STATUS 4')
    check(raw[bv['status1']:bv['status1'] + 7] == bytes.fromhex('C7040701000000'), 'successful full dry run is cached as STATUS 1')
    check(raw[bv['handler'] + 0x72:bv['handler'] + 0x76] == bytes.fromhex('837D0801') and
          raw[bv['handler'] + 0x15f:bv['handler'] + 0x163] == bytes.fromhex('837D0801'),
          'craft-one and craft-ten handlers both require STATUS 1, not a count')
    for at in [bv['apply_call'], bv['rollback_call']]:
        altered = copy.copy(c)
        b = bytearray(raw)
        b[at] = 0x90
        altered.img = bytes(b)
        check(not Resolver(altered, doc).run()[2]['preview'], f'changed call at {at:#x} disables preview')
    check(entry not in json.loads((ROOT / 'sigdb/symbols/server.d/stations.json').read_text())['symbols'],
          'no dedicated preview hook declared')
    # Shared read dependency declarations, independently resolved on both pinned executables.
    for side, path, image, expected in [
        ('client', client, c, bv['reads']),
        ('server', server, s, [0x1b0d90, 0x1b5fa0, 0x1b0f7b, 0x1b0ea4, 0x2081c0, 0x1b8310]),
    ]:
        defs = {name: doc for name, doc, _ in compose(side)}
        dep_symbols = copy.deepcopy(defs['craft-preview.json']['symbols'])
        for name in ['items/InventoryRemoveItems', 'items/InventoryRollback']:
            dep_symbols[name] = defs['items.json']['symbols'][name]
        dep_symbols['stations/BaseStockForPlayer'] = defs['stations.json']['symbols']['stations/BaseStockForPlayer']
        dep_names = ['items/InventoryRemoveItems', 'items/InventoryPageFetch', 'stations/MaterialPageFetchRet',
                     'stations/MaterialPreferredPageFetchRet', 'stations/BaseStockForPlayer', 'items/InventoryRollback']
        dep_doc = {'symbols': dep_symbols, 'features': {'reads': {'symbols': dep_names}}}
        resolved, _, supported = Resolver(image, dep_doc).run()
        check(supported['reads'], side + ' complete native read/rollback dependencies resolve')
        for name, rva in zip(dep_names, expected):
            check(resolved[name]['rva'] == rva, f'{side} {name} = {rva:#x}')
        remove, fetch, loop, preferred, stock, rollback = expected
        check(image.img[loop:loop + 7] == bytes.fromhex('44386C24607554'),
              side + ' a failed page fetch is silently skipped by InventoryRemoveItems')
        check(image.img[remove + 0x25a:remove + 0x271] == bytes.fromhex('4533C045897C240833D245896C2404488D4DB045882C24'),
              side + ' the skip path can return error zero and an unpaid remainder')
        check(image.img[fetch + 0xd4:fetch + 0xd8] == bytes.fromhex('41C6061F'),
              side + ' missing native inventory view reports error 0x1f')
        for entry, extent, label in [(remove, 0x2dd, 'material implementation'), (fetch, 0x10c, 'page fetch'),
                                     (stock, 0x174, 'base stock'), (rollback, 0x508, 'rollback')]:
            check(unwind_covers(path, entry, extent), side + ' full code-state extent covers ' + label)
        for ret in [loop, preferred]:
            altered = copy.copy(image)
            b = bytearray(image.img)
            b[ret - 5] = 0x90
            altered.img = bytes(b)
            check(not Resolver(altered, dep_doc).run()[2]['reads'], f'{side} changed fetch call at {ret - 5:#x} disables reads')
        altered = copy.copy(image)
        b = bytearray(image.img)
        b[loop - 4] ^= 1
        altered.img = bytes(b)
        check(not Resolver(altered, dep_doc).run()[2]['reads'], side + ' disagreeing page-fetch targets disable reads')
    # GitHub #132 (0.2.0-dev.31.12): the crafting menu's type-1 query starts its descriptor at 0x40 (| 0x08 for one
    # workshop), so RecipeApply pays the dry run with RecipePayAlt, never InventoryPay. Resolve that route's sites.
    check(raw[bv['descriptor']:bv['descriptor'] + 9] == bytes.fromhex('66C78580070000' '4000'),
          'the craft query descriptor starts at 0x40')
    check(raw[bv['workshop']:bv['workshop'] + 7] == bytes.fromhex('808D8007000008'), 'one workshop adds only the inputs-only bit 0x08')
    check(raw[bv['mode0']:bv['mode0'] + 7] == bytes.fromhex('C6858107000000') and
          raw[bv['mode2']:bv['mode2'] + 7] == bytes.fromhex('C6858107000002'),
          'the query sets stock mode 0 or 2')
    check(raw[apply_fn + 0xb3:apply_fn + 0xb7] == bytes.fromhex('A8407507') and rel(apply_fn + 0xbe) == bv['alt'][0],
          'RecipeApply: descriptor bit 0x40 calls RecipePayAlt (returns to RecipePaid + 7)')
    alt_symbols = {}
    for _, part, _ in compose('client'):
        alt_symbols.update(part.get('symbols', {}))
    alt_names = ['rules/RecipePayAlt', 'stations/client.CraftAltTakeRet', 'stations/client.CraftAltStockRead',
                 'stations/client.CraftStockTable', 'stations/client.CraftAltStockTakeRet']
    alt_doc = {'symbols': alt_symbols, 'features': {'alt': {'symbols': alt_names}}}
    found, _, features = Resolver(c, alt_doc).run()
    check(features['alt'], 'complete RecipePayAlt preview route resolves')
    for name, rva in zip(alt_names, bv['alt']):
        check(found[name]['rva'] == rva, f'{name} = {rva:#x}')
    alt = bv['alt'][0]
    check(rel(alt + 0x72) == bv['pay_material'] and rel(alt + 0x19e) == bv['pay_material'],
          'both RecipePayAlt takes are the observed PayMaterial')
    check(raw[alt + 0x18:alt + 0x1f] == bytes.fromhex('80B9B100000000'), 'RecipePayAlt branches on stock mode tx+0xb1')
    check(raw[bv['alt'][3]:bv['alt'][3] + 8] == bytes.fromhex('488D8110160000C3'), 'the client stock table getter is bases + 0x1610')
    check(raw[alt + 0xab:alt + 0xb1] == bytes.fromhex('41BC04000000') and raw[alt + 0x1d4:alt + 0x1d9] == bytes.fromhex('B804000000'),
          'RecipePayAlt answers 4 only after a short owner take, in both modes')
    check(rel(alt + 0x85) == bv['short_line'] and rel(alt + 0x1b1) == bv['short_line'] and
          raw[bv['short_line']:bv['short_line'] + 3] == bytes.fromhex('32C0C3'),
          'the short-line override check is compiled out (always false)')
    check(unwind_covers(client, alt, 0x1f4), 'client full code-state extent covers RecipePayAlt')
    server_names = set()
    for _, part, _ in compose('server'):
        server_names.update(part.get('symbols', {}))
    check(not any(n in server_names for n in alt_names[1:]), 'the RecipePayAlt preview sites are declared for clients only')
    for at in [alt + 0x72, alt + 0x19e, alt + 0xcf]:
        altered = copy.copy(c)
        b = bytearray(raw)
        b[at] = 0x90
        altered.img = bytes(b)
        check(not Resolver(altered, alt_doc).run()[2]['alt'], f'changed RecipePayAlt call at {at:#x} disables the route')
    print(f'craft preview sigdb: {checks} passed, 0 failed')


if __name__ == '__main__':
    main()
