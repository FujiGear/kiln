#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Layouts kiln.ui reads from the build since 0.2.0-dev.32.14 (pr-s5-ui batch 2), on the static client exe copies given
with --exe (read as files, never run; no installed-game default):

  - the character preview's stock factory call (its config's fields, the result's status and instance) and stock target
    description (its fields and last byte): preview/factory.*, preview/target.* (feature ui.character_preview_backend);
  - the main menu footer's text object (its two lines' frame slots: ui/footer.text_next) (feature ui.menu_footer);
  - the footer's window call (ui/MainMenuFooterWindowCall: optional, no feature's input; without it Kiln's copy keeps the
    game's window call, as when the copy cannot redirect it).

On every given exe: each capture is an input of its feature alone and no capture is a fixed value; where they resolve,
the derived layout is what 0.2.0-dev.32.13 compiled in (the HISTORIC tables: test-only, Kiln has no fallback to them);
removing one probe's patterns turns off its feature and no other (the window call: no feature at all).
"""
import argparse
import copy
import re
import sys
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'tools/sigport'))
from peimg import Image  # noqa: E402
from sides import merged  # noqa: E402
from sigdb_check import Resolver  # noqa: E402

PREVIEW = 'ui.character_preview_backend'
FOOTER = 'ui.menu_footer'
FACTORY = ('config', 'resources', 'renderer', 'shared', 'color_helper', 'size', 'flag', 'result', 'status', 'made')
TARGET = ('desc', 'width', 'height', 'depth', 'flags_at', 'kind', 'format', 'usage_at', 'zero_q0', 'zero_q1', 'zero_d',
          'zero_b0', 'zero_b1')
GROUPS = {
    PREVIEW: {
        'probes': ('@preview/ClientCreate.factory', '@preview/ClientCreate.result', '@preview/StockTarget.contract'),
        'captures': tuple(f'preview/factory.{n}' for n in FACTORY) + tuple(f'preview/target.{n}' for n in TARGET),
        'code': ('native/services/ui/character_preview.cpp',),
    },
    FOOTER: {
        'probes': ('@ui/MainMenuFooter.next_line',),
        'captures': ('ui/footer.text_next',),
        'code': ('native/services/ui/menu_footer.cpp',),
    },
}
WINDOW_CALL = 'ui/MainMenuFooterWindowCall'
# 0.2.0-dev.32.13's compiled-in values (character_preview.cpp FactoryConfig, result[0x20] + 8, d[0x30] + 0x04..0x16;
# menu_footer.cpp's 0x150-byte text object; menu_footer.h kWindowCallAt)
HISTORIC_FACTORY = {'resources': 0, 'renderer': 8, 'shared': 0x10, 'color_helper': 0x18, 'size': 0x20, 'flag': 0x28,
                    'status': 0, 'made': 8}
HISTORIC_TARGET = {'width': 4, 'height': 8, 'depth': 0xc, 'flags_at': 0x10, 'kind': 0x14, 'format': 0x15, 'usage_at': 0x16}
ROOMS = {'config': 0x30, 'result': 0x20, 'target': 0x30, 'text': 0x200}  # Kiln's storage (character_preview.cpp, menu_footer.cpp)
WIDTH = {'resources': 8, 'renderer': 8, 'shared': 8, 'color_helper': 8, 'size': 8, 'flag': 1, 'status': 1, 'made': 8,
         'width': 4, 'height': 4, 'depth': 4, 'flags_at': 4, 'kind': 1, 'format': 1, 'usage_at': 2, 'zero_q0': 8,
         'zero_q1': 8, 'zero_d': 4, 'zero_b0': 1, 'zero_b1': 1}


def s8(v):
    return v - 0x100 if v >= 0x80 else v


def derived(c, symbols):
    v = {k: r['value'] for k, r in c.items() if r.get('ok')}
    out = {}
    f = {n: s8(v[f'preview/factory.{n}']) for n in FACTORY}
    out['factory'] = {n: f[n] - f['config'] for n in ('resources', 'renderer', 'shared', 'color_helper', 'size', 'flag')}
    out['factory'].update(status=f['status'] - f['result'], made=f['made'] - f['result'])
    out['config_extent'] = max(out['factory'][n] + WIDTH[n] for n in ('resources', 'renderer', 'shared', 'color_helper',
                                                                      'size', 'flag'))
    out['result_extent'] = max(out['factory'][n] + WIDTH[n] for n in ('status', 'made'))
    t = {n: s8(v[f'preview/target.{n}']) for n in TARGET}
    out['target'] = {n: t[n] - t['desc'] for n in HISTORIC_TARGET}
    out['target_extent'] = max(t[n] - t['desc'] + WIDTH[n] for n in TARGET if n != 'desc')
    out['text'] = v['ui/footer.text_next'] - v['ui/footer.text']
    out['text_fields'] = max(v[f'ui/footer.{n}'] for n in ('text_node', 'text_shown', 'text_color', 'text_flags', 'text_bits',
                                                            'text_color2', 'text_flags2', 'text_size')) + 8 - v['ui/footer.text']
    out['window'] = symbols[WINDOW_CALL]['rva'] - symbols['ui/MainMenuFooter']['rva'] if symbols.get(WINDOW_CALL, {}).get('ok') else None
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--exe', type=Path, action='append', required=True, help='a static client exe copy (repeat)')
    args = parser.parse_args()
    doc = merged(ROOT / 'sigdb/symbols/client.json')
    checks = 0
    for feature, g in GROUPS.items():
        for probe in g['probes']:
            assert probe in doc['features'][feature]['symbols'], f'{probe} is not an input of {feature}'
            users = sorted(f for f, d in doc['features'].items() if probe in d.get('symbols', []))
            assert users == [feature], f'{probe} is an input of {users}'
            checks += 2
        for name in g['captures']:
            assert 'value' not in doc['constants'].get(name, {}), f'{name} is compiled data, not a capture'
            users = sorted(f for f, d in doc['features'].items() if name in d.get('constants', []))
            assert users == [feature], f'{name} is an input of {users}, not of {feature} alone'
            checks += 2
        code = ''.join((ROOT / p).read_text() for p in g['code'])
        prefix = 'preview/(?:factory|target)' if feature == PREVIEW else 'ui/footer'
        read = set(re.findall(rf'"({prefix}\.[A-Za-z0-9_]+)"', code)) & set(g['captures'])
        assert read == set(g['captures']), f'{feature}: the code does not read {sorted(set(g["captures"]) - read)}'
        checks += 1
    users = sorted(f for f, d in doc['features'].items() if WINDOW_CALL in d.get('symbols', []))
    assert users == [], f'{WINDOW_CALL} is an input of {users}: the window call is optional'
    assert '"ui/MainMenuFooterWindowCall"' in (ROOT / 'native/services/ui/menu_footer.cpp').read_text()
    checks += 2
    for exe in args.exe:
        label = exe.parent.name
        image = Image(exe)
        symbols, constants, features = Resolver(image, doc).run()
        assert features[PREVIEW] and features[FOOTER], f'{label}: {PREVIEW} or {FOOTER} off'
        d = derived(constants, symbols)
        assert d['factory'] == HISTORIC_FACTORY, f'{label}: factory layout {d["factory"]}'
        assert d['target'] == HISTORIC_TARGET, f'{label}: target layout {d["target"]}'
        assert d['config_extent'] <= ROOMS['config'] and d['result_extent'] <= ROOMS['result'], label
        assert d['target_extent'] == 0x2f and d['target_extent'] <= ROOMS['target'], f'{label}: target extent {d["target_extent"]:#x}'
        assert d['text'] == 0x150 and d['text_fields'] <= d['text'] <= ROOMS['text'], f'{label}: text object {d["text"]:#x}'
        assert d['window'] == 0x4b, f'{label}: window call at {d["window"]}'
        checks += 6
        lost = [(p, f) for f, g in GROUPS.items() for p in g['probes']] + [(WINDOW_CALL, None)]
        for probe, feature in lost:
            changed = copy.deepcopy(doc)
            for strategy in changed['symbols'][probe]['find']:
                strategy['pattern'] = 'DE AD BE EF 11 22 33 44 55 66 77 88'
            held_symbols, _, held = Resolver(image, changed).run()
            moved = sorted(f for f in features if held.get(f) != features[f])
            want = [feature] if feature else []
            assert moved == want, f'{label}: losing {probe} changes {moved}, expected {want}'
            if feature is None:
                assert not held_symbols[WINDOW_CALL]['ok'], label
            checks += 1
        print(f'PASS {label}: preview factory/target and footer text object as 32.13, window call +0x4b; each lost probe '
              f'holds its own feature alone (the window call none)', flush=True)
    print(f'ui layouts sigdb: {checks} checks passed across {len(args.exe)} static exes')


if __name__ == '__main__':
    main()
