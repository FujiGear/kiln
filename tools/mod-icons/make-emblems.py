#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Kiln's default mod emblems: one 256 x 256 sRGB PNG per engine family (kiln, shroudforge, eml, xhl, other).

The approved masters live in launcher/src/assets/mod-icons/ (the launcher shows them, Kiln.Ui embeds the same files); this
script is how they were made, so a change to the design starts here. Each emblem is a die modelled as a height field in a
256-unit space, sampled at 2x: chamfered transparent corners, an eight-pixel outer inset, a double metal rim, four
corner studs, radial engraving and a raised central glyph lit from the upper left (docs/kiln/modding/manifest.md, "icon").

The Kiln flame and the ShroudForge smith's tools are traced from two of the game's journal glyphs, read from the
player's own game files (never committed): pass the folder holding journal_icons_flame.png and
journal_icons_blacksmith.png with --glyphs. The other three glyphs are drawn here.

    python3 tools/mod-icons/make-emblems.py --glyphs <folder> [--out launcher/src/assets/mod-icons]
"""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, PngImagePlugin

# family, enamel, metal, glyph (DESIGN: Kiln ember brown + copper, ShroudForge aubergine + lilac silver, EML blue-green +
# sea silver, XHL moss + pale brass, Other slate + pewter)
FAMILIES = [
    ('kiln', (90, 53, 43), (226, 166, 100), 'journal_icons_flame'),
    ('shroudforge', (53, 46, 73), (194, 168, 205), 'journal_icons_blacksmith'),
    ('eml', (36, 69, 71), (156, 204, 191), 'crystal'),
    ('xhl', (56, 67, 45), (192, 201, 140), 'bough'),
    ('other', (53, 62, 80), (181, 197, 217), 'compass'),
]
SEED = 3202


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--glyphs', type=Path, required=True, help='folder with journal_icons_flame.png and journal_icons_blacksmith.png')
    ap.add_argument('--out', type=Path, default=Path(__file__).resolve().parents[2] / 'launcher/src/assets/mod-icons')
    a = ap.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    srgb = PngImagePlugin.PngInfo()
    srgb.add(b'sRGB', b'\x00')

    s = 2
    n = s * 256
    y, x = np.mgrid[0:n, 0:n] / s + 0.25
    dx, dy = x - 128, y - 128
    r = np.hypot(dx, dy)
    angle = np.arctan2(dy, dx)
    edge = np.minimum.reduce([x - 8, 248 - x, y - 8, 248 - y, (222 - np.abs(dx) - np.abs(dy)) / 1.4142])
    rng = np.random.default_rng(SEED)

    def field(scale):
        tile = Image.fromarray(rng.integers(0, 256, size=(scale, scale), dtype='uint8'))
        return np.asarray(tile.resize((n, n), Image.Resampling.BICUBIC)).astype(float) / 255 - .5

    grain = field(256)
    patina = field(16) + .65 * field(44)

    def ridge(distance, width):
        return np.clip(1 - abs(distance) / width, 0, 1)

    for name, enamel, metal, stamp in FAMILIES:
        mask = Image.new('L', (n, n))
        pen = ImageDraw.Draw(mask)

        def polygon(points, fill=255):
            pen.polygon([(int(p * s), int(q * s)) for p, q in points], fill)

        if stamp.startswith('journal'):
            glyph = Image.open(a.glyphs / (stamp + '.png')).convert('RGBA').getchannel('A')
            glyph = glyph.crop(glyph.getbbox())
            factor = min(118 * s / glyph.width, 124 * s / glyph.height)
            glyph = glyph.resize((round(glyph.width * factor), round(glyph.height * factor)), Image.Resampling.LANCZOS)
            mask.paste(glyph, ((n - glyph.width) // 2, (n - glyph.height) // 2))
        elif stamp == 'crystal':
            polygon([(121, 185), (87, 148), (75, 106), (99, 122)])
            polygon([(135, 185), (159, 118), (181, 101), (173, 145)])
            polygon([(128, 183), (106, 109), (128, 63), (150, 109)])
            polygon([(128, 82), (119, 109), (128, 136), (132, 112)], 0)
        elif stamp == 'bough':
            polygon([(103, 187), (118, 148), (132, 117), (148, 93), (129, 138), (109, 189)])
            for pts in [[(119, 152), (99, 145), (82, 122), (106, 129)], [(127, 131), (111, 112), (108, 89), (123, 104)],
                        [(140, 108), (137, 89), (151, 65), (155, 88)], [(117, 157), (134, 137), (164, 131), (146, 150)],
                        [(134, 123), (151, 103), (177, 95), (161, 115)]]:
                polygon(pts)
        else:
            for i in range(8):
                ang = i * np.pi / 4
                length = 66 if i % 2 == 0 else 41

                def point(rad, off, ang=ang):
                    return (128 + rad * np.cos(ang) - off * np.sin(ang), 128 + rad * np.sin(ang) + off * np.cos(ang))
                polygon([point(length, 0), point(15, 10), point(0, 0), point(15, -10)])
            pen.ellipse((116 * s, 116 * s, 140 * s, 140 * s), fill=0)
            polygon([(128, 117), (137, 128), (128, 139), (119, 128)])
        relief = np.asarray(mask.filter(ImageFilter.GaussianBlur(1.55 * s))) / 255
        glyph = np.asarray(mask) / 255
        # chamfered frame, turned ribs, engraved sun ticks and corner rivets
        frame = 4 * ridge(edge - 4, 3) + 2 * ridge(edge - 10, 1.5)
        rings = 3.5 * ridge(r - 94, 2.2) + 2.4 * ridge(r - 86, 1.6) + 1.1 * ridge(r - 77, 1)
        ticks = ((np.cos(angle * 48) > .89) & (r > 87) & (r < 92)).astype(float)
        rivet = np.hypot(abs(dx) - 95, abs(dy) - 95)
        corners = np.maximum(0, 1 - rivet / 4.4)
        # a lozenge stamped at each cardinal point of the border
        gem = np.minimum(abs(dx) * .65 + abs(abs(dy) - 104), abs(dy) * .65 + abs(abs(dx) - 104))
        crest = 3.4 * np.clip(1 - gem / 5, 0, 1)
        height = frame + rings + ticks + 5 * corners + crest + 7 * relief + .75 * patina + .21 * grain
        gy, gx = np.gradient(height, s ** -1)
        light = np.clip(-gx * .57 - gy * .82, -2, 2)
        metalness = np.maximum.reduce([glyph, np.clip(frame * .35, 0, 1), np.clip(rings * .37, 0, 1), ticks * .65, corners, crest * .3])
        base = np.array(enamel) + (13 * (1 - r / 150) - 18 * (x + y - 155) / 350 + 15 * patina + 6 * grain)[:, :, None]
        base -= (np.clip((r - 73) / 8, 0, 1) * np.clip((86 - r) / 4, 0, 1) * 11)[:, :, None]
        brass = np.array(metal) + (19 * np.cos(angle + 2.35) + 22 * patina + 10 * grain)[:, :, None]
        rgb = base * (1 - metalness[:, :, None]) + brass * metalness[:, :, None]
        rgb += (light * 41 + np.clip(light, 0, 2) ** 2 * 4)[:, :, None]
        rgba = np.dstack([np.clip(rgb, 0, 255), np.clip(edge * s, 0, 1) * 255]).astype('uint8')
        Image.fromarray(rgba).resize((256, 256), Image.Resampling.LANCZOS).save(a.out / f'default-{name}.png', pnginfo=srgb)


if __name__ == '__main__':
    main()
