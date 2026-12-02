#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The vfx/vfx.gpc fixtures of the binding-layout tests (cook/bindings.json, tests/test_bindings.cpp).

    python3 -I gpc_fixtures.py make --new <vfx.gpc of client 27063612>   writes vfx-f4783aed.gpc and vfx-e69e178e.gpc here
    python3 -I gpc_fixtures.py check                                      both fixtures hold the lists bindings.json names

vfx-f4783aed.gpc is the GpcResource of clients 27054636 and 27063612 as the game has it (byte-identical on both), taken
from a read-only copy with `tools/kfc/kfc.py --game <copy> get ad606c3f-f737-51b2-9617-e0c5aba82b11 keen::GpcResource`.
The resources of client 26430625 are not kept, so vfx-e69e178e.gpc is derived from it: VfxUpdateDescriptorSetLayout
without its binding 81 (g_cellData), the later records moved down and their name offsets kept pointing at their names.
That list hashes to e69e178e, the value Kiln's modules were built against on 26430625 (no other single or pair of
removals does): what the hash covers (name, type, stride, order) is proven; the other fields are the new build's.
"""
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
NAME = b"VfxUpdateDescriptorSetLayout"


def arr(b, field):
    rel, n = struct.unpack_from("<iI", b, field)
    return (field + rel if n else 0), n


def layout_of(b):
    lay, nl = arr(b, 0x28)
    for i in range(nl):
        at = lay + i * 28
        na, nn = arr(b, at)
        if bytes(b[na:na + nn]) == NAME:
            return at
    raise SystemExit("no VfxUpdateDescriptorSetLayout")


def bindings(b):
    ba, nb = arr(b, layout_of(b) + 0x0c)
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


def main():
    if sys.argv[1:2] == ["make"] and sys.argv[2:3] == ["--new"]:
        new = Path(sys.argv[3]).read_bytes()
        (HERE / "vfx-f4783aed.gpc").write_bytes(new)
        (HERE / "vfx-e69e178e.gpc").write_bytes(without(new, b"g_cellData"))
    elif sys.argv[1:] != ["check"]:
        raise SystemExit(__doc__)
    for want, count in (("f4783aed", 84), ("e69e178e", 83)):
        rows = bindings((HERE / f"vfx-{want}.gpc").read_bytes())
        got = f"{fnv(rows):08x}"
        print(f"vfx-{want}.gpc: {len(rows)} bindings, hash {got}")
        if got != want or len(rows) != count:
            raise SystemExit(f"vfx-{want}.gpc: expected {count} bindings hashing to {want}")


if __name__ == "__main__":
    main()
