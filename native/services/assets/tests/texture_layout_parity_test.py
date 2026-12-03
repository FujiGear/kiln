#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Static proof of texture-header literals moved to kiln.types. Explicit copies only; never execute them."""
import argparse
import csv
import json
import sys
from pathlib import Path
sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'tools/kfc'))
from kfc.refl import extract

# Historical values are test evidence, never runtime defaults. Nested hash and uint2 element locations
# are included, as are the sizes/widths the production reader checks before touching resource bytes.
EXPECTED = {
    'keen::UiTextureResource': (56, {
        'data': ('keen::ResourceContentReference', 0), 'size': ('keen::uint2', 40),
        'type': ('keen::TextureType', 48), 'format': ('keen::PixelFormat', 49),
        'levelCount': ('keen::uint8', 50), 'isTiled': ('keen::bool', 51)}),
    'keen::RenderTextureResource': (72, {
        'width': ('keen::uint16', 0), 'height': ('keen::uint16', 2), 'levelCount': ('keen::uint8', 8),
        'format': ('keen::PixelFormat', 10), 'content': ('keen::ResourceContentReference', 16)}),
    'keen::ResourceContentReference': (32, {'hash': ('keen::ContentHash', 0)}),
}
WIDTHS = {'keen::uint8': 1, 'keen::uint16': 2, 'keen::uint2': 8, 'keen::bool': 1,
          'keen::ContentHash': 16, 'keen::TextureType': 1, 'keen::PixelFormat': 1}
ENUMS = {'keen::TextureType': ('Texture2D', 1), 'keen::PixelFormat': ('R8G8B8A8_unorm', 37)}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--exe', action='append', type=Path, required=True)
    p.add_argument('--results', type=Path, help='directory of complete before/after sigdb_check JSONs')
    p.add_argument('--out', type=Path, help='build-parity.tsv')
    a = p.parse_args()
    rows = []
    checks = 0
    for exe in a.exe:
        build = exe.parent.name
        types = {t['name']: t for t in extract(exe)['types']}
        values = 0
        absent = []
        client = build.startswith('client-')
        for name, (size, fields) in EXPECTED.items():
            if name not in types and not client:
                absent.append(name)
                continue
            t = types[name]
            assert t['size'] == size, (build, name, t['size'], size)
            assert t['kind'] == 18, (build, name, 'not a struct')
            values += 1
            for field, (kind, offset) in fields.items():
                fs = [f for f in t['fields'] if f['name'] == field]
                assert len(fs) == 1 and (fs[0]['type'], fs[0]['offset']) == (kind, offset), (build, name, field, fs)
                values += 1
        for name, width in WIDTHS.items():
            if name not in types and not client:
                continue
            assert types[name]['size'] == width, (build, name, 'width')
            values += 1
        for name, (entry, old) in ENUMS.items():
            if name not in types and not client:
                continue
            vs = [v['value'] for v in types[name]['values'] if v['name'] == entry]
            assert vs == [old], (build, name, entry, vs)
            values += 1
        # The second lane of the reflected uint2 is the old UiTexture height location.
        if 'keen::uint2' in types:
            assert types['keen::uint2']['size'] == 8
            values += 1
        # Both migrated write entry points already refused a dedicated server before touching a header.
        # Keep the shared pixel decoder byte-for-byte unchanged: servers lack the UI texture type.
        store = (ROOT / 'native/services/assets/store.cpp').read_text().split('KilnResult op_icon_register(')[1].split('Key k;')[0]
        override = (ROOT / 'native/services/assets/assets.cpp').read_text().split('KilnResult texture_override_img(')[2].split('Rgba sized')[0]
        assert store.index('if (!g_client') < store.index('load_layout(')
        assert override.index('if (!g_client') < override.index('load_layout(')
        row = {'build': build, 'moved_values_checked': values,
               'texture_writes_before': client, 'texture_writes_after': client,
               'absent_texture_types': ','.join(absent)}
        if a.results:
            before = json.loads((a.results / f'before-{build}.json').read_text())
            after = json.loads((a.results / f'after-{build}.json').read_text())
            for section in ('symbols', 'constants', 'features'):
                changed = sum(v != after[section].get(k) for k, v in before[section].items())
                assert not changed, (build, section, changed)
                row[f'changed_{section}'] = changed
            for section in ('symbols', 'constants'):
                row[f'failed_{section}_before'] = sum(not v['ok'] for v in before[section].values())
                row[f'failed_{section}_after'] = sum(not v['ok'] for v in after[section].values())
        rows.append(row)
        checks += values
        print(f'PASS {build}: {values} historical texture values/widths match reflection', flush=True)
    if a.out:
        with a.out.open('w') as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0]), delimiter='\t')
            w.writeheader()
            w.writerows(rows)
    print(f'texture layout parity: {checks} checks passed across {len(rows)} static exes')


if __name__ == '__main__':
    main()
