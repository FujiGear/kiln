#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""What kiln.ui reads from the game for its game-look UI, extracted from the LOCAL game install for the offline render
harness (native/services/ui/tests/render_harness/README.md), with tools/kfc, into OUT (outside the tree; never commit it):

    OUT/bundle.bin    keen::FbUiBundle (the UI configuration)
    OUT/layout.txt    the reflection of every type it uses ("type NAME SIZE HASH KIND", "field OWNER NAME OFFSET TYPE"),
                      the UI font resource's types, and one "texture GUIDHEX" line per texture written
    OUT/res/*.bin     the keen::UiTextureResource of each texture field the harness asks for
    OUT/blobs/*.bin   their pixel blobs and the UI fonts' files (Latin, Cyrillic, Thai: the ones under 2.5 MB), named
                      "<size>-<h0>-<h1>-<h2>" in hex
    OUT/fonts.bin     keen::UiFontResource

    game_ui_data.py OUT PATHS [--game DIR]     PATHS: the harness's --paths output ("art PATH", "sound PATH", and
                                               "prefix PATH": every texture field below that path, e.g. inputAssets)

Prints OUT when done; prints nothing and exits 1 when the game is not there (the harness then uses its placeholders).
"""
import os
import struct
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
repo = here.parents[4]
sys.path.insert(0, str(repo / "tools" / "kfc"))

FONT_TYPES = ["keen::UiFontResource", "keen::UiFontLanguageGroupResource", "keen::UiGlyphSetResource", "keen::UiFontRange",
              "keen::TtfFontResource"]
UI_TEXTURE = 0xF9E86997
MAX_FONT = int(2.5 * 1024 * 1024)


def main():
    if len(sys.argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    out = Path(sys.argv[1])
    want = [l.split(None, 1) for l in Path(sys.argv[2]).read_text().splitlines() if l.strip()]
    # a copy of the game folder (--game or KILN_GAME); never a default into the installed game
    given = sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else os.environ.get("KILN_GAME")
    if not given:
        print("game_ui_data: no game folder (pass --game DIR or set KILN_GAME): the harness uses its placeholders",
              file=sys.stderr)
        return 1
    game = Path(given)
    exe = game / "enshrouded.exe"
    if not exe.is_file():
        return 1
    stamp = out / "complete"
    # the paths and the installed build (a game update re-extracts: the harness must not check an older build's data)
    st = exe.stat()
    key = f"build {st.st_size} {st.st_mtime_ns}\n" + "\n".join(" ".join(w) for w in want)
    if stamp.is_file() and stamp.read_text() == key:
        print(out)
        return 0
    try:
        from kfc.archive import ContentHash, Kfc, ResourceKey
        from kfc.refl import TypeDb
    except ImportError:
        return 1
    try:
        kfc = Kfc(game)
        types = TypeDb.from_exe(exe)
    except Exception as e:  # no index, an exe kfc cannot read
        print(f"game_ui_data: {e}", file=sys.stderr)
        return 1
    bundle_t = types.get("keen::FbUiBundle")
    keys = kfc.resources_of_type(bundle_t["hash"]) if bundle_t else []
    if not keys:
        return 1
    bundle = kfc.read(keys[0])
    (out / "res").mkdir(parents=True, exist_ok=True)
    (out / "blobs").mkdir(parents=True, exist_ok=True)
    (out / "bundle.bin").write_bytes(bundle)

    def walk(path):
        """The offset and type of a dotted field path below keen::FbUiBundle (None when the build lacks it)."""
        t, off = bundle_t, 0
        for seg in path.split("."):
            t = types.resolve(t)
            f = next((f for f in types.all_fields(t) if f["name"] == seg), None) if t else None
            if f is None:
                return None, None
            off += f["offset"]
            t = types.get(f["type"])
        return off, t

    def images_below(t, off, depth=0):
        """The offsets of every texture reference (a field `image` of a UiTexture or UiNineSliceTexture) below a type."""
        t = types.resolve(t)
        if t is None or depth > 12:
            return
        for f in types.all_fields(t):
            ft = types.get(f["type"])
            if f["name"] == "image" and f["type"] in ("keen::UiImageReference", "keen::UiTextureResourceReference"):
                yield off + f["offset"]
            elif ft is not None and types.resolve(ft) is not None and types.all_fields(types.resolve(ft)):
                yield from images_below(ft, off + f["offset"], depth + 1)

    lines, textures, missing = [], [], []
    wanted = []  # (path or None, offset of the reference)
    for kind, path in want:
        if kind == "art":
            off, _ = walk(path.split("#")[0] + ".image")
            if off is None:
                missing.append(path)
            else:
                wanted.append((path, off))
        elif kind == "prefix":
            off, t = walk(path)
            if off is not None:
                wanted += [(None, o) for o in images_below(t, off)]
    seen = set()
    for path, off in wanted:
        guid = bundle[off:off + 16]
        if guid == bytes(16) or guid in seen:
            if guid == bytes(16) and path:
                missing.append(path)
            continue
        seen.add(guid)
        try:
            res = kfc.read(ResourceKey(guid, UI_TEXTURE, 0))
            h = ContentHash(res[:16])
            blob = kfc.read_content(h)
        except Exception:
            if path:
                missing.append(path)
            continue
        hexid = guid.hex()
        (out / "res" / f"{hexid}.bin").write_bytes(res)
        (out / "blobs" / f"{h[0]:x}-{h[1]:x}-{h[2]:x}-{h[3]:x}.bin").write_bytes(blob)
        textures.append(hexid)

    # the UI font resource and its smaller fonts (the Latin faces, Cyrillic, Thai)
    font_t = types.get("keen::UiFontResource")
    fkeys = kfc.resources_of_type(font_t["hash"]) if font_t else []
    if fkeys:
        fres = kfc.read(fkeys[0])
        (out / "fonts.bin").write_bytes(fres)
        f_off, f_count = struct.unpack_from("<iI", fres, 0)
        for i in range(min(f_count, 64)):
            at = f_off + i * 32
            if at < 0 or at + 16 > len(fres):
                break
            h = ContentHash(fres[at:at + 16])
            if h[0] > MAX_FONT:
                continue
            try:
                (out / "blobs" / f"{h[0]:x}-{h[1]:x}-{h[2]:x}-{h[3]:x}.bin").write_bytes(kfc.read_content(h))
            except Exception:
                pass

    # the reflection: every type the bundle and the font resource use, with all their fields (base classes flattened)
    closure = types.closure(["keen::FbUiBundle"] + FONT_TYPES)
    for t in closure["types"]:
        lines.append(f"type {t['name']} {t['size']} {t['hash']:x} {t['kind']}")
        for f in types.all_fields(t):  # none for a type that is not a struct
            lines.append(f"field {t['name']} {f['name']} {f['offset']:x} {f['type']}")
    lines += [f"texture {x}" for x in textures]
    (out / "layout.txt").write_text("\n".join(lines) + "\n")
    if missing:
        print(f"game_ui_data: not on this build: {', '.join(missing)}", file=sys.stderr)
    stamp.write_text(key)
    print(out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
