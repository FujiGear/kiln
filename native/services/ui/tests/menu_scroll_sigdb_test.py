#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The scrolling pause menu's layouts from the build (sigdb/symbols/client.d/ui.json, feature ui.menu_scroll), on the
static client exe copies given with --exe (read as files, never run; no installed-game default).

Since 0.2.0-dev.32.14 menu_scroll.cpp compiles in no field of the game's scroll parameters, scrollbar block, frame
builder or scroll layout: they are captured per build (ui/list.*: the recipe-info list's frame slots, ui/params.tail,
ui/frame.*, ui/scroll.layout_tail) and resolved by menu_scroll.h. On every given exe:
  1. each capture is an input of ui.menu_scroll alone, and no capture is a fixed value;
  2. where the captures resolve, menu_scroll.h's arithmetic gives the values 0.2.0-dev.32.13 compiled in (the HISTORIC
     table below is that contract, test-only: Kiln has no fallback to it);
  3. removing one probe's patterns (a rewritten body) turns off ui.menu_scroll and no other feature.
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

FEATURE = 'ui.menu_scroll'
PROBES = ('@ui/InfoScroller.scrollbar', '@ui/ScrollParamsInit.end', '@ui/UiVStack.frame', '@ui/ScrollLayoutBegin.frame')
CAPTURES = (
    'ui/list.params', 'ui/list.bar', 'ui/list.bar_flag_a', 'ui/list.bar_cfg_a', 'ui/list.bar_cfg_a_hi', 'ui/list.bar_cfg_b',
    'ui/list.bar_cfg_b_hi', 'ui/list.bar_size24_a', 'ui/list.bar_size24_b', 'ui/list.bar_size24_c', 'ui/list.bar_size20',
    'ui/list.bar_cfg_c', 'ui/list.params_bar', 'ui/list.bar_flag_b', 'ui/list.bar_copy_tail', 'ui/list.hot_key_mask',
    'ui/list.hot_keys', 'ui/list.global_focus', 'ui/params.tail', 'ui/cfg.scrollbar_a_hi', 'ui/cfg.scrollbar_b_hi',
    'ui/frame.node', 'ui/frame.tail', 'ui/scroll.layout_tail')
# 0.2.0-dev.32.13's compiled-in values (menu_scroll.h kParamsSize ... kBarSizes, menu_scroll.cpp's buffers and +8)
HISTORIC = {
    'params_size': 0x104, 'global_focus': 0x32, 'hot_key_mask': 0x40, 'hot_keys': 0x18, 'scroll_bar': 0x44,
    'bar_size': 0xc0, 'bar_cfg_a': 0x44, 'bar_cfg_b': 0x24, 'bar_cfg_c': 0x4, 'bar_flag_a': 0x7c, 'bar_flag_b': 0x90,
    'bar_sizes': [0x88, 0x80, 0x84, 0x8c], 'node': 8,
}
ROOMS = {'params': 0x200, 'bar': 0x100, 'builder': 0x80, 'layout': 0x800}  # menu_scroll.cpp's storage
XMM = 16  # movups stores 16 bytes


def derived(c):
    """menu_scroll.h's resolve_params_layout and resolve_frame_layout, over sigdb constant results."""
    v = {k: c[k]['value'] for k in CAPTURES + ('ui/cfg.scrollbar_a', 'ui/cfg.scrollbar_b')}
    p, b = v['ui/list.params'], v['ui/list.bar']
    return {
        'params_size': v['ui/params.tail'] + XMM, 'global_focus': v['ui/list.global_focus'] - p,
        'hot_key_mask': v['ui/list.hot_key_mask'] - p, 'hot_keys': v['ui/list.hot_keys'],
        'scroll_bar': v['ui/list.params_bar'] - p, 'bar_size': v['ui/list.bar_copy_tail'] + XMM,
        'bar_cfg_a': v['ui/list.bar_cfg_a'] - b, 'bar_cfg_b': v['ui/list.bar_cfg_b'] - b, 'bar_cfg_c': v['ui/list.bar_cfg_c'] - b,
        'bar_flag_a': v['ui/list.bar_flag_a'] - b, 'bar_flag_b': v['ui/list.bar_flag_b'] - b,
        'bar_sizes': [v[f'ui/list.bar_size24_{x}'] - b for x in 'abc'] + [v['ui/list.bar_size20'] - b],
        'node': v['ui/frame.node'],
        # the checks resolve_* make besides
        'halves': (v['ui/list.bar_cfg_a_hi'] - v['ui/list.bar_cfg_a'], v['ui/list.bar_cfg_b_hi'] - v['ui/list.bar_cfg_b'],
                   v['ui/cfg.scrollbar_a_hi'] - v['ui/cfg.scrollbar_a'], v['ui/cfg.scrollbar_b_hi'] - v['ui/cfg.scrollbar_b']),
        'builder_size': v['ui/frame.tail'] + 1, 'layout_size': v['ui/scroll.layout_tail'] + 1,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--exe', type=Path, action='append', required=True, help='a static client exe copy (repeat)')
    args = parser.parse_args()
    doc = merged(ROOT / 'sigdb/symbols/client.json')
    checks = 0
    feature = doc['features'][FEATURE]
    for name in CAPTURES:
        assert name in feature['constants'], f'{name} is not an input of {FEATURE}'
        assert 'value' not in doc['constants'].get(name, {}), f'{name} is compiled data, not a capture'
        users = sorted(f for f, d in doc['features'].items() if name in d.get('constants', []))
        assert users == [FEATURE], f'{name} is an input of {users}, not of {FEATURE} alone'
        checks += 3
    code = (ROOT / 'native/services/ui/menu_scroll.cpp').read_text() + (ROOT / 'native/services/ui/menu_scroll.h').read_text()
    read = set(re.findall(r'"(ui/(?:list|params|frame|scroll)\.[A-Za-z0-9_]+)"', code))
    assert read == set(CAPTURES) - {'ui/cfg.scrollbar_a_hi', 'ui/cfg.scrollbar_b_hi'}, f'menu_scroll reads {sorted(read)}'
    checks += 1
    for exe in args.exe:
        label = exe.parent.name
        image = Image(exe)
        symbols, constants, features = Resolver(image, doc).run()
        resolved = all(constants.get(n, {}).get('ok') for n in CAPTURES + ('ui/cfg.scrollbar_a', 'ui/cfg.scrollbar_b'))
        if resolved:
            got = derived(constants)
            for key, want in HISTORIC.items():
                assert got[key] == want, f'{label}: {key} is {got[key]}, 32.13 compiled in {want}'
                checks += 1
            assert got['halves'] == (XMM,) * 4, f'{label}: the config halves are not 32-byte runs: {got["halves"]}'
            assert got['params_size'] <= ROOMS['params'] and got['bar_size'] <= ROOMS['bar'], label
            assert got['node'] + 8 <= got['builder_size'] <= ROOMS['builder'], label
            assert got['node'] + 8 <= got['layout_size'] <= ROOMS['layout'], label
            assert got['scroll_bar'] + got['bar_size'] <= got['params_size'], label
            checks += 5
        else:
            # The oldest client keeps ui.menu_scroll off (ui/sysmenu.column has one capture there); its frame builder
            # (ui/UiVStack, captured from the column's set-up) does not resolve either. Nothing else may change.
            assert not features[FEATURE], f'{label}: {FEATURE} on without its captures'
            checks += 1
        for probe in PROBES:
            changed = copy.deepcopy(doc)
            for strategy in changed['symbols'][probe]['find']:
                strategy['pattern'] = 'DE AD BE EF 11 22 33 44 55 66 77 88'
            _, _, held = Resolver(image, changed).run()
            moved = sorted(f for f in features if held.get(f) != features[f])
            want = [FEATURE] if features[FEATURE] else []
            assert moved == want, f'{label}: losing {probe} changes {moved}, expected {want}'
            assert not held[FEATURE], f'{label}: losing {probe} leaves {FEATURE} on'
            checks += 2
        state = 'on' if features[FEATURE] else 'off'
        print(f'PASS {label}: {FEATURE} {state}; {"values as 32.13" if resolved else "captures absent (feature off)"}; '
              f'each lost probe holds {FEATURE} alone', flush=True)
    print(f'menu_scroll sigdb: {checks} checks passed across {len(args.exe)} static exes')


if __name__ == '__main__':
    main()
