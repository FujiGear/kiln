#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""EMBER #1: qualify items.transfer.sort (sigdb server.d/items.json) on static copies of the pinned client (26430625,
5d9ef2f1) and dedicated server (26430253, f0d824be): the files are read, never run.

What it pins, on both exes (the sort handler gameplay/InventorySort is the same function on both, only displacements
differ): items/SortTxReady is right after the sort's own InventoryTxInit with the transaction at rbp + items/sort.tx and r14
the program context (PlayerInput at [r14 + items/sort.input], the target at + gameplay/pi.sort.target); items/SortTake takes
slot dil of page ebx (slot id = ebx | dil << 32) on that transaction, and items/SortTakeNext is the branch a failed take
takes: the next slot (inc dil; cmp dil, 8; jb SortTake); items/SortPut is right after the put's slot id is made from r15
(page r15 >> 3 of the array at rbp + items/sort.pages, slot r15 & 7), with rax copied to the put's slot argument and to
rsi (the selection tracking) after it, and r15 is the put loop's counter; and a changed byte at each site turns the
feature off."""
import argparse
import copy
import hashlib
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
CLIENT = '5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77'
SERVER = 'f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2'
NEEDED = ['gameplay/InventoryActions', '@gameplay/InventoryActions.container_ops', '@gameplay/InventorySort.target',
          'items/InventoryTxInit', 'items/SortTxReady', '@items/SortTxReady.input', 'items/SortTake', 'items/SortPut']


def check(ok, text):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(text)
    print('PASS ' + text, flush=True)


def doc_for(side):
    parts = {name: doc for name, doc, _ in compose(side)}
    symbols, constants = {}, {}
    for doc in parts.values():
        for k, v in doc.get('symbols', {}).items():
            if k in NEEDED:
                symbols[k] = copy.deepcopy(v)
        constants.update(copy.deepcopy(doc.get('constants', {})))
    feature = parts['items.json']['features']['items.transfer.sort']
    return {'symbols': symbols, 'constants': constants,
            'features': {'sort': {'symbols': list(feature['symbols']), 'constants': list(feature['constants'])}}}


def rel(raw, at):
    return at + 5 + struct.unpack_from('<i', raw, at + 1)[0]


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('--client', required=True)
    args.add_argument('--server', required=True)
    args = args.parse_args()
    client, server = Path(args.client), Path(args.server)
    check(hashlib.sha256(client.read_bytes()).hexdigest() == CLIENT, 'qualified client identity (26430625)')
    check(hashlib.sha256(server.read_bytes()).hexdigest() == SERVER, 'qualified dedicated identity (26430253)')
    expect = {
        'server': (Image(server), {'gameplay/InventorySort': 0x19f360, 'items/SortTxReady': 0x19f632, 'items/SortTake': 0x19f760,
                                   'items/SortTakeNext': 0x19f88a, 'items/SortPut': 0x19fb11, 'items/InventoryTxInit': 0x1b9300},
                   {'slot_id': 0x926ad0, 'take': 0x1b9620, 'put': 0x1b79f0}),
        'client': (Image(client), {'gameplay/InventorySort': 0x3fe080, 'items/SortTxReady': 0x3fe352, 'items/SortTake': 0x3fe480,
                                   'items/SortTakeNext': 0x3fe5aa, 'items/SortPut': 0x3fe831, 'items/InventoryTxInit': 0x419140},
                   None),
    }
    for side, (image, rvas, calls) in expect.items():
        doc = doc_for(side)
        found, consts, features = Resolver(image, doc).run()
        check(features['sort'], f'{side}: items.transfer.sort resolves')
        for name, rva in rvas.items():
            check(found[name]['ok'] and found[name]['rva'] == rva, f'{side}: {name} = {rva:#x}')
        check((consts['items/sort.tx']['value'], consts['items/sort.pages']['value'], consts['items/sort.input']['value'],
               consts['gameplay/pi.sort.target']['value']) == (0xeb0, 0xb8, 0x10, 0x74),
              f'{side}: the transaction at rbp+0xeb0, the page array at rbp-0x48 (disp8 0xb8), PlayerInput at [ctx+0x10], target +0x74')
        raw = image.img
        sort, ready, take, nxt, put = (rvas[n] for n in ('gameplay/InventorySort', 'items/SortTxReady', 'items/SortTake',
                                                         'items/SortTakeNext', 'items/SortPut'))
        # the handler's entry: rbx = [rdx+0x10] (PlayerInput), r14 = rdx, ebx = [rbx+0x74] (the target); r14 is not
        # written again before the put loop (0x19f94b on the server: mov r14,[rbp+0x288]; docs/re/items.md section 13)
        check(raw[sort + 0x1f:sort + 0x26] == bytes.fromhex('488B5A104C8BF2') and raw[sort + 0x30:sort + 0x33] == bytes.fromhex('8B5B74'),
              f'{side}: the handler reads PlayerInput from [rdx+0x10] and keeps rdx in r14; the target is [PlayerInput+0x74]')
        # SortTxReady: right after call InventoryTxInit, whose rcx was lea rcx,[rbp+0xeb0] (the transaction)
        check(raw[ready - 5] == 0xE8 and rel(raw, ready - 5) == rvas['items/InventoryTxInit'],
              f'{side}: SortTxReady follows the call of InventoryTxInit')
        lea_tx = bytes.fromhex('488D8DB00E0000')
        check(raw[ready - 0xd4:ready - 0xcd] == lea_tx, f'{side}: InventoryTxInit initializes rbp+0xeb0 (lea rcx,[rbp+0xeb0])')
        # SortTake: movzx edx,dil; mov ecx,ebx; call slot id; ...; lea rdx,[rbp+0xeb0]; call takeFromSlot; a failed
        # or empty take jumps to SortTakeNext
        check(raw[take:take + 6] == bytes.fromhex('400FB6D78BCB') and raw[take + 0x16:take + 0x1d] == bytes.fromhex('488D95B00E0000'),
              f'{side}: SortTake: slot dil of page ebx, taken on the transaction at rbp+0xeb0')
        check(raw[take + 0x27:take + 0x2c] == bytes.fromhex('807C243000') and raw[take + 0x2c:take + 0x2e] == bytes.fromhex('0F85') and
              raw[take + 0x32:take + 0x37] == bytes.fromhex('837C244000') and raw[take + 0x37:take + 0x39] == bytes.fromhex('0F84') and
              take + 0x3d + struct.unpack_from('<i', raw, take + 0x39)[0] == nxt,
              f'{side}: a failed take and an empty one both branch to SortTakeNext')
        check(raw[nxt:nxt + 0x10] == bytes.fromhex('488B74246040FEC74080FF08') + raw[nxt + 0x0c:nxt + 0x10] and
              raw[nxt + 0x0c:nxt + 0x0e] == bytes.fromhex('0F82') and nxt + 0x12 + struct.unpack_from('<i', raw, nxt + 0x0e)[0] == take,
              f'{side}: SortTakeNext is the next slot: mov rsi,[rsp+0x60]; inc dil; cmp dil,8; jb SortTake')
        # SortPut: rcx = page r15 >> 3 of [rbp-0x48], dl = r15 & 7, call slot id; then rax goes to r8 (the put's slot)
        # and rsi (selection tracking); the loop counts r15 up to r14 (the stacks)
        check(raw[put - 0x1d:put - 5] == bytes.fromhex('488B45B8410FB6D7498BCF80E207' '48C1E903488B0CC88B09') and raw[put - 5] == 0xE8,
              f'{side}: SortPut follows the slot id of page r15 >> 3 (array at rbp-0x48), slot r15 & 7')
        check(raw[put + 0x1b:put + 0x21] == bytes.fromhex('4C8BC0488BF0') and raw[put + 0x21] == 0xE8,
              f'{side}: after SortPut rax is the put\'s slot (r8) and the tracked slot (rsi)')
        tail = raw[put:put + 0xe0]
        check(bytes.fromhex('49FFC74983C5184D3BFE') in tail, f'{side}: the put loop: inc r15; add r13,0x18; cmp r15,r14')
        if calls:
            check(rel(raw, take + 6) == calls['slot_id'] and rel(raw, put - 5) == calls['slot_id'] and
                  rel(raw, take + 0x22) == calls['take'] and rel(raw, put + 0x21) == calls['put'],
                  f'{side}: the slot id builder 0x926ad0, takeFromSlot 0x1b9620 and the put 0x1b79f0')
            # the slot id builder: [rsp+0x18] = ecx (the entity), [rsp+0x1c] = dl (the index), rax = the qword
            check(raw[calls['slot_id']:calls['slot_id'] + 14] == bytes.fromhex('894C2418885424 1C488B442418C3'.replace(' ', '')),
                  f'{side}: a slot id is entity | index << 32 (the builder stores ecx and dl and reads the qword)')
        # a changed byte at each site turns the feature off
        for at in (ready - 5, take + 1, put + 1):
            altered = copy.copy(image)
            b = bytearray(raw)
            b[at] ^= 0x01
            altered.img = bytes(b)
            check(not Resolver(altered, doc).run()[2]['sort'], f'{side}: a changed byte at {at:#x} turns items.transfer.sort off')
    print(f'sort keep sigdb: {checks} passed, 0 failed')


if __name__ == '__main__':
    main()
