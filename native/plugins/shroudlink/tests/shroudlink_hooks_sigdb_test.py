#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""kiln-shroudlink's hook points as sigdb names (since 0.2.0-dev.32.16), against explicit static executable copies.

    python3 -I native/plugins/shroudlink/tests/shroudlink_hooks_sigdb_test.py --exe <enshrouded_server.exe> --exe ...

Never runs the game. Per exe (servers and clients: shroudlink also runs in the game client's singleplayer host):
  - every hook point resolves where the signatures upstream/server/src/hooks.rs compiled in until 0.2.0-dev.32.13
    found it (HISTORICAL below, the old lookup: its own signature, else its alternatives in order, each one unique
    match in .text), or stays unresolved where they found nothing, so every shroudlink feature is on or off as before;
  - on the builds Kiln has a record of (the 7 exes) all 14 resolve;
  - shroudlink/* are no input of any sigdb feature: losing one changes no feature (shroudlink then turns off the
    shroudlink feature of that hook point alone, hooks.rs `problem`);
  - Kiln's build of hooks.rs compiles in no signature: each one is upstream's standalone build's
    (`#[cfg(not(feature = "kiln"))]`), and the kiln build asks KilnApi.symbol for "shroudlink/<name>".
"""
import argparse
import copy
import json
import re
import sys
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools/sigport"))
from peimg import Image  # noqa: E402
from sides import merged  # noqa: E402
from sigdb_check import Resolver, parse  # noqa: E402

# hooks.rs POINTS at 0.2.0-dev.32.13 (shroudlink v0.8.0): name -> (feature, signature)
HISTORICAL = {
    "set_string": ("Channel", "48 89 5C 24 10 55 56 57 41 54 41 57 48 83 EC 30"),
    "next_pending": ("Channel", "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 54 41 55 41 56 41 57 48 83 EC 20 8B 7C 24 70"),
    "mark_sent": ("Channel", "48 89 74 24 20 57 48 83 EC 20 83 B9 E4 01 00 00 00"),
    "quick_stack": ("Inventory", "48 89 5C 24 18 48 89 4C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 20 FE FF FF 48 81 EC E0 02 00 00 48 8B 72 18"),
    "area_deposit": ("Inventory", "48 89 5C 24 18 48 89 4C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 20 FE FF FF 48 81 EC E0 02 00 00 4C 8B FA"),
    "move_all": ("MoveAll", "48 89 4C 24 08 55 53 56 57 41 54 41 56 48 8D AC 24 A8 FC FF FF"),
    "boot_system": ("WorldContext", "48 89 5C 24 18 55 56 57 41 56 41 57 48 8D AC 24 30 8E FF FF"),
    "build_ctx": ("WorldContext", "C6 81 A8 71 00 00 00 48 8B 42 08 48 89 01"),
    "dispatch_events": ("GameEvents", "40 56 41 55 41 56 48 83 EC 40 48 8B 31 45 33 ED 4C 8B F1 4C 39 A9"),
    "impact_get_self": ("Buffs", "40 57 48 83 EC 20 48 8B 02 48 8B F9 4D 8B 08 8B 08 85 C9 74 ?? 0F B7 C1 49 8B 48 30 48 89 5C 24 38"),
    "impact_apply_buff": ("Buffs", "4C 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 80"),
    "give_items": ("Items", "4C 89 4C 24 20 48 89 54 24 10 48 89 4C 24 08 55 53 56 57 41 54 41 55 41 56 48 8D AC 24 60 FF FF FF"),
    "take_items": ("Items", "40 53 55 57 41 54 41 56 48 83 EC 60"),
    "init_ctx": ("WorldContext", "33 D2 33 C0 48 89 11 48 89 51 08 48 89 51 10 48 89 51 18 48 89 51 20 48 89 51 28 48 89 51 30 48 89 51 38 48 89 51 40 48 89 51 48 48 89 51 50 48 89 51 58 48 89 51 60 48 89 51 68 48 89 51 70 48 89 51 78 48 89 81 80 00 00 00"),
}
# hooks.rs ALTERNATIVES at 0.2.0-dev.32.13: tried in order after the own signature
ALTERNATIVES = [
    ("init_ctx", "33 D2 48 8D 81 18 01 00 00 88 91 8C 00 00 00 88 91 B0 00 00 00 48 89 91 E0 00 00 00 48 89 11 48 89 51 08 48 89 51 10 48 89 51 18 48 89 51 20 48 89 51 28 48 89 51 30 48 89 51 38 48 89 51 40 48 89 51 48 48 89 51 50 48 89 51 58 48 89 51 60 48 89 51 68 48 89 51 70 48 89 51 78"),
]
KNOWN = {"client-26430625", "client-27054636", "client-27063612", "client-27093864", "server-26430253", "server-27054986",
         "server-27094742"}
HOOKS = ROOT / "native/plugins/shroudlink/upstream/server/src/hooks.rs"
SIGDB = ROOT / "sigdb/symbols/server.d/shroudlink.json"


def historical(image, name):
    """hooks.rs' old find_point: the own signature's one .text match, else each alternative's, else None."""
    for sig in [HISTORICAL[name][1]] + [s for n, s in ALTERNATIVES if n == name]:
        hits = [m.start() for m in parse(sig)[0].finditer(image.text)]
        if len(hits) == 1:
            return image.text_va + hits[0]
    return None


def static_source():
    """sigdb holds the old signatures in the old order; Kiln's build of hooks.rs compiles in none of them."""
    doc = json.loads(SIGDB.read_text(encoding="utf-8"))["symbols"]
    assert set(doc) == {f"shroudlink/{n}" for n in HISTORICAL}, f"shroudlink.json names: {sorted(doc)}"
    for name, (_feature, sig) in HISTORICAL.items():
        want = [sig] + [s for n, s in ALTERNATIVES if n == name]
        got = [f["pattern"] for f in doc[f"shroudlink/{name}"]["find"]]
        assert got == want and all("scope" not in f and "offset" not in f for f in doc[f"shroudlink/{name}"]["find"]), \
            f"shroudlink/{name}: {got} != the old signatures {want}"
    src = HOOKS.read_text(encoding="utf-8")
    for name, (feature, sig) in HISTORICAL.items():
        row = re.search(r'HookPoint \{ name: "' + name + r'", feature: Feature::' + feature + r', (.*?) \}', src)
        assert row, f"hooks.rs has no {name} row"
        assert row.group(1) == f'#[cfg(not(feature = "kiln"))] signature: "{sig}"', \
            f"hooks.rs {name}: the signature is not upstream's standalone build's alone: {row.group(1)!r}"
    alts = src.index("pub const ALTERNATIVES")
    assert src[:alts].rstrip().endswith('#[cfg(not(feature = "kiln"))]'), "ALTERNATIVES is compiled into Kiln's build"
    assert 'format!("shroudlink/{}", point.name)' in src, "the kiln build does not ask sigdb for shroudlink/<name>"
    return 1


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", type=Path, action="append", required=True)
    args = ap.parse_args()
    checks = static_source()
    names = {f"shroudlink/{n}" for n in HISTORICAL}
    for exe in args.exe:
        build = exe.parent.name
        side = "server" if "server" in exe.name else "client"
        doc = merged(ROOT / f"sigdb/symbols/{side}.json")
        image = Image(exe)
        full = Resolver(image, doc)
        syms, _consts, feats = full.run()
        assert names == {n for n in doc["symbols"] if n.startswith("shroudlink/")}, f"{build}: shroudlink/* differ"
        for name in HISTORICAL:
            old = historical(image, name)
            got = syms.get(f"shroudlink/{name}", {})
            new = got["rva"] if got.get("ok") else None
            assert new == old, f"{build}: {name}: sigdb {got} != the old lookup's {old}"
            if build in KNOWN:
                assert new is not None, f"{build}: {name} does not resolve"
            checks += 1
        for feature, f in doc["features"].items():
            assert not names & set(f.get("symbols", [])), f"{feature} lists a shroudlink/* name: they are no feature input"

        def layered(lost=None):
            """Every feature with the shroudlink/* layer resolved again (one name lost), the rest as resolved."""
            changed = copy.deepcopy(doc)
            if lost:
                changed["symbols"][lost]["find"] = [{"pattern": "DE AD BE EF 11 22 33 44 55 66 77 88"}]
            again = Resolver(image, changed)
            for n, r in syms.items():  # no whole-exe rescans for the unchanged names
                if n not in names:
                    again.symbols[n], again.state[n] = r, 2
            again.const_votes = copy.deepcopy(full.const_votes)  # shroudlink/* capture nothing
            again.sym_votes = copy.deepcopy(full.sym_votes)
            return again.run()[2]

        assert layered() == feats, f"{build}: the layered baseline differs from the full resolution"
        for name in sorted(names):
            moved = {n for n, on in layered(name).items() if on != feats.get(n)}
            assert not moved, f"{build}: losing {name} changed {sorted(moved)}"
            checks += 1
        print(f"PASS {build}: shroudlink's hook points resolve where its compiled-in signatures did; no feature reads them",
              flush=True)
    print(f"shroudlink hooks sigdb: {checks} checks passed across {len(args.exe)} static exes")


if __name__ == "__main__":
    main()
