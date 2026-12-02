#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline checks of the sigdb definitions clickable chat lines read (sigdb/symbols/client.d/chatui-rich.json,
feature chat.ui.click; GitHub #44 phase 3); no game process.

1. Every sigdb name chat_click.cpp reads is gated by chat.ui.click; its only mid hook is at chatui/LineTextReturn. Every
   name the feature lists is declared or captured.
2. With client exes (KILN_CLIENT_EXES=a:b:c or KILN_CLIENT_EXE; read as files, never run; never the Steam folder): the
   feature resolves; on the builds measured (26430625 5d9ef2f1, 27054636 9dc2f50d, 27063612 20f1d447) the captures
   have the values the static proofs read (out/chat-click-native/static-proofs.txt); LineRender's prologue puts its frame
   pointer lr.entry below its return address; LineRender has exactly two callers, the HUD chat's and the Social tab's
   (so its return address tells them apart); and a broken capture turns off only its own feature.
"""
import copy
import hashlib
import os
import re
import struct
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(root / 'tools/sigport'))
from peimg import Image  # noqa: E402
from sigdb_check import Resolver  # noqa: E402
from sides import merged  # noqa: E402

doc = merged(str(root / 'sigdb/symbols/client.json'))
for name in [n for n, d in doc.get('symbols', {}).items() if isinstance(d, dict) and 'sig' in d and 'find' not in d]:
    doc.setdefault('sigs', {})[name] = doc['symbols'].pop(name)['sig']
F = doc['features']
for name in ('chat.ui.click',):
    assert name in F, 'feature missing: ' + name
declared = set(doc['symbols']) | set(doc['constants'])
captured = set()
for d in doc['symbols'].values():
    for f in d.get('find', []) if isinstance(d, dict) else []:
        captured |= set(re.findall(r'\{([^}:]+):rel32\}', f.get('pattern', '')))
for fname in ('chat.ui.click',):
    for n in F[fname]['symbols'] + F[fname]['constants']:
        assert n in declared or n in captured, f'{fname} lists {n}, which sigdb does not declare or capture'


def gated(*features):
    out = set()
    for f in features:
        out |= set(F[f]['symbols']) | set(F[f]['constants'])
    return out


def names(path):
    code = (root / path).read_text()
    return code, set(re.findall(r'"((?:chatui|chat|ui)/[A-Za-z0-9_.]+)"', code))


click_code, click_used = names('native/services/ui/chat_click.cpp')
assert click_used, 'chat_click.cpp names no sigdb symbol'
assert click_used <= gated('chat.ui.click'), \
    f'chat_click.cpp reads names chat.ui.click does not gate: {sorted(click_used - gated("chat.ui.click"))}'
hooks = re.findall(r'install_checked\(g_api, g_owner, (\w+),', click_code)
assert hooks == ['site'] and 'sym("chatui/LineTextReturn", &site)' in click_code, 'chat_click.cpp hooks LineTextReturn only'
assert '"chat/ChatLogAdd"' not in click_code, 'chat_click.cpp never hooks ChatLogAdd (chat_log.cpp does)'
for call in re.findall(r'logf\([^;]*;', click_code, re.S):
    assert 'text' not in re.sub(r'"[^"]*"', '', call), f'a kiln.log line with chat text? {call[:80]}'

exes = [p for p in os.environ.get('KILN_CLIENT_EXES', '').split(':') if p] or \
    ([os.environ['KILN_CLIENT_EXE']] if os.environ.get('KILN_CLIENT_EXE') else [])
exes = [e for e in exes if '.local/share/Steam' not in e]
if not exes:
    print('chat_click_sigdb: names gated; no client exe given (KILN_CLIENT_EXES), resolve checks skipped')
    sys.exit(0)

WANT = {  # what the static proofs read on every measured build (out/chat-click-native/static-proofs.txt)
    'chatui/lr.entry': -0x378, 'chatui/lr.textobj_node': 0x1c8, 'chatui/line.tag1': 0x160, 'chatui/line.tag2': 0x164,
}
MEASURED = ('5d9ef2f1', '9dc2f50d', '20f1d447')


def broken(d, symbol, old, new):
    d = copy.deepcopy(d)
    f = d['symbols'][symbol]['find'][0]
    assert old in f['pattern'], (symbol, old)
    f['pattern'] = f['pattern'].replace(old, new, 1)
    return d


def calls_to(image, target):
    """Direct calls (E8) and jumps (E9) to `target` in the image's .text (an over-approximation: any matching bytes)."""
    data, va = image.text, image.text_va
    out = []
    for op in (b'\xe8', b'\xe9'):
        at = data.find(op)
        while 0 <= at <= len(data) - 5:
            if va + at + 5 + struct.unpack_from('<i', data, at + 1)[0] == target:
                out.append((va + at, op[0]))
            at = data.find(op, at + 1)
    return out


for exe in exes:
    path = Path(exe)
    assert path.is_file(), exe
    image = Image(path)
    sha = hashlib.sha256(path.read_bytes()).hexdigest()

    def resolve(d):
        return Resolver(image, copy.deepcopy(d)).run()

    syms, consts, feats = resolve(doc)
    for fname in ('chat.ui.click',):
        assert feats[fname], f'{fname} does not resolve on {sha[:8]}'
    if sha[:8] in MEASURED:
        for name, value in WANT.items():
            v = consts[name]['value']
            v = v - (1 << 32) if name == 'chatui/lr.entry' and v >= 1 << 31 else v
            assert consts[name]['ok'] and v == value, f'{sha[:8]} {name}: {consts[name]}'
    lr = syms['chatui/LineRender']['rva']
    img = image.img
    # mov rax, rsp first: rax is the return address's slot; lea rbp, [rax + entry] then puts it at rbp - entry
    assert bytes(img[lr:lr + 3]) == bytes.fromhex('488BC4'), 'LineRender starts with mov rax, rsp'
    entry = consts['chatui/lr.entry']['value']
    entry = entry - (1 << 32) if entry >= 1 << 31 else entry
    assert -0x10000 < entry < 0 and struct.unpack_from('<i', bytes(img[lr + 17:lr + 21]))[0] == entry
    # exactly two callers: the HUD chat's loop and the Social tab's (direct calls; no tail jump)
    callers = calls_to(image, lr)
    rets = sorted(at + 5 for at, op in callers if op == 0xE8)
    assert all(op == 0xE8 for _, op in callers), f'{sha[:8]}: a jump to LineRender'
    assert rets == sorted([syms['chatui/HudLineReturn']['rva'], syms['chatui/SocialLineReturn']['rva']]), \
        f'{sha[:8]}: LineRender callers {[hex(r) for r in rets]}'
    # LineTextReturn: a call's return point inside LineRender
    site = syms['chatui/LineTextReturn']['rva']
    assert lr < site < lr + 4096 and img[site - 5] == 0xE8
    # a missing piece turns off only its own feature
    f = resolve(broken(doc, '@chatui/LineRender.entry', '48 8D A8', '48 8D A9'))[2]
    assert not f['chat.ui.click'] and f['chat.ui.rich'], 'entry: only clicks go'
    print(f'chat_click_sigdb: {sha[:8]}: clicks resolve; LineRender has the two chats as callers; a broken capture switches '
          'off only its own feature')
print(f'chat_click_sigdb: all checks passed ({len(exes)} exe(s))')
