#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check kiln.rules.base_count's sigdb names (sigdb/symbols/server.d/rules-base-count.json, feature rules.base_count) on
explicit read-only copies of the game; never runs the game.

Run with --exe for each supported build (no installed-game defaults), e.g. the 7 copies in
/mnt/Dongus/kiln-wave/sfi/out/binaries/{client,server}-<build>/. Per exe: the exact build, rules.base_count on, every name
at its reviewed address, every offset a capture (no fixed value) at its reviewed value, the altar checks calling
limits/AltarLimit; and the exact scope: no other feature reads a name of this file, and a lost pattern of this file
holds exactly rules.base_count and nothing else.
"""
import argparse
import copy
import hashlib
import json
import sys
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))
from peimg import Image  # noqa: E402
from sides import merged  # noqa: E402
from sigdb_check import Resolver  # noqa: E402

FRAGMENT = ROOT / "sigdb/symbols/server.d/rules-base-count.json"
FEATURE = "rules.base_count"
# sha256 -> (build, home_base_count's update, home_base_count_reset's, the reservation getter, the cursor check's
# match, limits/AltarLimit)
BUILDS = {
    "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2": ("server 26430253", 0xF9110, 0xF9330, 0x208DF0, 0x9E98B, 0x93DEA0),
    "d6037fd60049a7f4a596f8d5015441e27ffa8d607893ed57231d8cb1c08a3605": ("server 27054986", 0xFB040, 0xFB260, 0x20C960, 0x9FDD8, 0x94F1B0),
    "3eda8e4e573afc5cea38620d1cc00edfc9944ccab1dc2a9fe8360dfe7c3ed956": ("server 27094742", 0xFB040, 0xFB260, 0x20C960, 0x9FDD8, 0x94F740),
    "5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77": ("client 26430625", 0x339610, 0x339830, 0x4705A0, 0x29AEAB, 0xE96C80),
    "9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c": ("client 27054636", 0x33D3D0, 0x33D5F0, 0x476170, 0x29D668, 0xEB6670),
    "20f1d447dffba3f027295ce8923296305b3ca7cd3db7e582c6030b958c306e9d": ("client 27063612", 0x33D3D0, 0x33D5F0, 0x476170, 0x29D668, 0xEB7150),
    "12360f808cd3116e4169269e7f8ffd012cdb37ed38956c8dbfebf3bc0bb4bc33": ("client 27093864", 0x33D500, 0x33D720, 0x4762A0, 0x29D798, 0xEB77E0),
}
# ServerProgressSystem: Flame level +0x14, count +0x1c, highest altar level +0x20; BaseIdComponent abandoned +0x28; the
# bases system's 16 reservation slots (docs/re/build.md sections 11 and 14)
CONSTANTS = {"rules/basecount.abandoned": 0x28, "rules/basecount.count": 0x1C, "rules/basecount.highest": 0x20,
             "rules/basecount.level": 0x14, "rules/basecount.slots": 16}
# the patterns of this file (each lost one must hold exactly rules.base_count), and the names their captures make
PATTERNS = ["rules/BaseCount", "rules/BaseCountReset", "@rules/BaseCountReserved.body", "rules/BaseLimitCursor",
            "@rules/BaseLimit.reclaim", "@rules/BaseLimit.place"]
CAPTURED = {"rules/BaseLimitFn", "rules/BaseCountReserved"}


def check(ok, message):
    if not ok:
        raise AssertionError(message)


def definitions():
    doc = json.loads(FRAGMENT.read_text())
    check(sorted(doc["symbols"]) == sorted(PATTERNS), f"the file's patterns: {sorted(doc['symbols'])}")
    check(sorted(doc["constants"]) == sorted(CONSTANTS), f"the file's constants: {sorted(doc['constants'])}")
    check(all("value" not in c for c in doc["constants"].values()), "every offset is a capture, none a fixed value")
    feature = doc["features"][FEATURE]
    check(set(feature["symbols"]) == set(PATTERNS) | CAPTURED | {"limits/AltarLimit"}, f"{FEATURE} symbols {feature['symbols']}")
    check(set(feature["constants"]) == set(CONSTANTS), f"{FEATURE} constants {feature['constants']}")
    check(list(doc["features"]) == [FEATURE], "the file declares one feature")
    native = (ROOT / "native/services/rules/base_count.cpp").read_text()
    for needle in ('feature(ks("rules.base_count"))', 'sym("rules/BaseLimitFn", &fn)', 'sym("limits/AltarLimit", &L.limit)',
                   "fn != L.limit", 'cst("rules/basecount.slots", &L.hard, 1, 255)'):
        check(needle in native, f"base_count.cpp lacks {needle}")
    print("PASS definitions: one feature, its patterns, captures only")


def run(exe):
    sha = hashlib.sha256(exe.read_bytes()).hexdigest()
    check(sha in BUILDS, f"{exe}: not a reviewed build ({sha[:8]})")
    build, count, reset, reserved, cursor, limit = BUILDS[sha]
    side = build.split()[0]
    check(side in exe.name or (side == "client" and "server" not in exe.name), f"{exe}: a {side} exe expected")
    doc = merged(ROOT / f"sigdb/symbols/{side}.json")
    image = Image(exe)
    syms, consts, feats = Resolver(image, doc).run()
    check(feats.get(FEATURE) is True, f"{build}: {FEATURE} is off")

    def rva(name):
        r = syms.get(name, {})
        check(r.get("ok") and "rva" in r, f"{build}: {name} did not resolve: {r}")
        return r["rva"]

    for name, want in (("rules/BaseCount", count), ("rules/BaseCountReset", reset), ("rules/BaseCountReserved", reserved),
                       ("rules/BaseLimitCursor", cursor), ("limits/AltarLimit", limit), ("rules/BaseLimitFn", limit)):
        check(rva(name) == want, f"{build}: {name} at {rva(name):#x}, reviewed {want:#x}")
    for probe in ("@rules/BaseCountReserved.body", "@rules/BaseLimit.reclaim", "@rules/BaseLimit.place"):
        check(syms.get(probe, {}).get("ok"), f"{build}: {probe}: {syms.get(probe)}")
    for name, want in CONSTANTS.items():
        got = consts.get(name, {})
        check(got.get("ok") and got["value"] == want, f"{build}: {name}: {got}, reviewed {want:#x}")

    # no other feature reads a name of this file
    mine = set(PATTERNS) | CAPTURED | set(CONSTANTS)
    for name, f in doc["features"].items():
        if name != FEATURE:
            stray = mine & (set(f.get("symbols", [])) | set(f.get("constants", [])))
            check(not stray, f"{build}: feature {name} reads {sorted(stray)}")

    # Lose one pattern at a time over the full resolution's bindings of every other name (no whole-exe scans for them):
    # exactly rules.base_count moves.
    def layered(lost=None):
        changed = copy.deepcopy(doc)
        if lost:
            changed["symbols"][lost]["find"] = [{"pattern": "DE AD BE EF 11 22 33 44 55 66 77 88"}]
        changed["symbols"] = {n: d for n, d in changed["symbols"].items() if n in PATTERNS}
        changed["constants"] = {n: d for n, d in changed["constants"].items() if n in CONSTANTS}
        resolver = Resolver(image, changed)
        for n, result in syms.items():
            if n not in PATTERNS and n not in CAPTURED:
                resolver.symbols[n] = result
                resolver.state[n] = 2
        for n, result in consts.items():
            if n not in CONSTANTS and result.get("ok"):
                resolver.const_votes[n] = [(result["value"], "unchanged baseline")]
        return resolver.run()[2]

    base = layered()
    check(base == feats, f"{build}: the layered baseline differs from the full resolution")
    for probe in PATTERNS:
        after = layered(probe)
        moved = {n for n in base if after[n] != base[n]}
        check(moved == {FEATURE}, f"{build}: lost {probe} changed {sorted(moved)}, expected exactly {FEATURE}")
    print(f"PASS {build}: {FEATURE} on, every name at its reviewed place, each lost pattern holds exactly {FEATURE}", flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--exe", type=Path, action="append", default=[])
    args = ap.parse_args()
    definitions()
    for exe in args.exe:
        run(exe)
    print(f"base count sigdb: {len(args.exe)} static exes checked")


if __name__ == "__main__":
    main()
