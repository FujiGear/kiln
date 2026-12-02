#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The vfx/vfx.gpc fixtures of the binding-layout tests (cook/bindings.json, tests/test_bindings.cpp).

    python3 -I gpc_fixtures.py make --new <vfx.gpc of client 27063612>   writes vfx-f4783aed.gpc and vfx-e69e178e.gpc here
    python3 -I gpc_fixtures.py check                                      both fixtures hold the lists and contracts bindings.json names
    python3 -I gpc_fixtures.py contracts                                  generates each layout's used per-set contracts from its fixture

vfx-f4783aed.gpc is the GpcResource of clients 27054636 and 27063612 as the game has it (byte-identical on both), taken
from a read-only copy with `tools/kfc/kfc.py --game <copy> get ad606c3f-f737-51b2-9617-e0c5aba82b11 keen::GpcResource`.
The resources of client 26430625 are not kept, so vfx-e69e178e.gpc is derived from it: VfxUpdateDescriptorSetLayout
without its binding 81 (g_cellData), the later records moved down and their name offsets kept pointing at their names.
That list hashes to e69e178e, the value Kiln's modules were built against on 26430625 (no other single or pair of
removals does): what the hash covers (name, type, stride, order) is proven; the other fields are the new build's.
"""
import json
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
NAME = b"VfxUpdateDescriptorSetLayout"
SET_NAMES = {0: b"GlobalDescriptorSetLayout", 1: NAME}
DATA = HERE.parents[1] / "cook/bindings.json"


def arr(b, field):
    rel, n = struct.unpack_from("<iI", b, field)
    return (field + rel if n else 0), n


def layout_of(b, name=NAME):
    lay, nl = arr(b, 0x28)
    for i in range(nl):
        at = lay + i * 28
        na, nn = arr(b, at)
        if bytes(b[na:na + nn]) == name:
            return at
    raise SystemExit(f"no {name.decode()}")


def bindings(b, name=NAME):
    ba, nb = arr(b, layout_of(b, name) + 0x0c)
    out = []
    for k in range(nb):
        e = ba + k * 24
        ea, el = arr(b, e)
        out.append((bytes(b[ea:ea + el]), b[e + 8], struct.unpack_from("<I", b, e + 0x10)[0]))
    return out


def fnv(rows):
    h = 0x811c9dc5
    for name, ty, stride in rows:
        for c in name + b"\0" + bytes([ty]) + struct.pack("<I", stride):
            h = ((h ^ c) * 0x01000193) & 0xffffffff
    return h


def without(b, name):
    b = bytearray(b)
    field = layout_of(b) + 0x0c
    ba, nb = arr(b, field)
    k = [r[0] for r in bindings(b)].index(name)
    for j in range(k + 1, nb):
        src = ba + j * 24
        rec = bytearray(b[src:src + 24])
        struct.pack_into("<i", rec, 0, struct.unpack_from("<i", rec, 0)[0] + 24)  # the name stays where it is
        b[src - 24:src] = rec
    b[ba + (nb - 1) * 24:ba + nb * 24] = bytes(24)
    struct.pack_into("<I", b, field + 4, nb - 1)
    return bytes(b)


def used_bindings():
    """Every descriptor the committed starter and linkable modules decorate, not a hand-maintained list."""
    used = {}
    for path in sorted((HERE.parents[1] / "shaders/build").glob("*.spv")):
        b = path.read_bytes()
        words = struct.unpack(f"<{len(b) // 4}I", b)
        decorations = {}
        at = 5
        while at < len(words):
            wc, op = words[at] >> 16, words[at] & 0xffff
            assert wc and at + wc <= len(words)
            if op == 71 and wc >= 4 and words[at + 2] in (33, 34):
                decorations.setdefault(words[at + 1], {})[words[at + 2]] = words[at + 3]
            at += wc
        for d in decorations.values():
            if 33 in d and 34 in d:
                used.setdefault(d[34], set()).add(d[33])
    assert used
    return used


def contracts(b, used):
    made_for = json.loads(DATA.read_text())["madeFor"]
    made = (HERE / f"vfx-{made_for}.gpc").read_bytes()
    sets = []
    for number, indices in sorted(used.items()):
        name = SET_NAMES[number]
        rows, original = bindings(b, name), bindings(made, name)
        slots = []
        for old_at in sorted(indices):
            game_name = original[old_at][0]
            matches = [(at, row) for at, row in enumerate(rows) if row[0] == game_name]
            if len(matches) != 1:
                raise SystemExit(f"set {number}: expected one binding named {game_name.decode()}")
            at, (_, ty, stride) = matches[0]
            slots.append({"binding": at, "name": game_name.decode(), "type": ty, "stride": stride})
        sets.append({"set": number, "layout": name.decode(), "bindings": sorted(slots, key=lambda s: s["binding"])})
    return sets


def main():
    if sys.argv[1:2] == ["make"] and sys.argv[2:3] == ["--new"]:
        new = Path(sys.argv[3]).read_bytes()
        (HERE / "vfx-f4783aed.gpc").write_bytes(new)
        (HERE / "vfx-e69e178e.gpc").write_bytes(without(new, b"g_cellData"))
    elif sys.argv[1:] not in (["check"], ["contracts"]):
        raise SystemExit(__doc__)
    doc = json.loads(DATA.read_text())
    used = used_bindings()
    if sys.argv[1:] == ["contracts"]:
        doc.pop("set", None)
        doc.pop("slots", None)
        doc["about"] = [
            "Per-build contracts for every descriptor set the committed particle modules reference; read by cook/bindings.cpp.",
            "Generated from tests/fixtures/vfx-<hash>.gpc and shaders/build/*.spv by tests/fixtures/gpc_fixtures.py contracts.",
            "Each layout's sets list the used bindings: number, game name, GraphicsDescriptorType and arraySizeOrBufferStride.",
            "The layout key remains FNV-1a over VfxUpdateDescriptorSetLayout (set 1); count is that list's size.",
            "The old e69e178e fixture is reconstructed by removing g_cellData from the new resource. Its set 0 is assumed, not captured.",
            "madeFor is the committed modules' layout; builds maps each measured client exe SHA-256 to its layout; unknown exes use the newest.",
            "Only set-1 binding numbers can be remapped. A changed binding in another set, or a changed type/stride, is refused.",
            "At the late check every used binding in every set must match; an unknown set-1 hash is still refused."
        ]
        for layout in doc["layouts"]:
            b = (HERE / f"vfx-{layout['hash']}.gpc").read_bytes()
            layout.pop("bindings", None)
            layout["sets"] = contracts(b, used)
        DATA.write_text(json.dumps(doc, indent=2) + "\n")
    for layout in doc["layouts"]:
        want, count = layout["hash"], layout["count"]
        b = (HERE / f"vfx-{want}.gpc").read_bytes()
        rows = bindings(b)
        got = f"{fnv(rows):08x}"
        print(f"vfx-{want}.gpc: {len(rows)} bindings, hash {got}; used sets {sorted(used)}")
        if got != want or len(rows) != count:
            raise SystemExit(f"vfx-{want}.gpc: expected {count} bindings hashing to {want}")
        if layout["sets"] != contracts(b, used):
            raise SystemExit(f"vfx-{want}.gpc: used per-set contracts differ from bindings.json")


if __name__ == "__main__":
    main()
