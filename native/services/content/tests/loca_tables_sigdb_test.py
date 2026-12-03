#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""content.loca_tables (kiln.content's text_language() and item_name(), since 0.2.0-dev.32.17) on explicitly supplied
static client exe copies, read as files, never run.

Run with python3 -I and --exe for each supported game client. For each exe: the pool layout resolves to the values the
build records pin (the selected and fallback slots, the slot's table pointer, the fallback language, LocaSlotFind, and
content/loca.language unchanged), and content.loca_tables is on. Then the S5 scope rule (briefs/pr-common.md): each of
the feature's four new probes, lost (its pattern rewritten, as a game update would), holds content.loca_tables and no
other feature: content.loca and content.loca_language, which share content/LocaLookup and content/loca.language, stay as
they were.
"""
import argparse
import copy
import hashlib
import json
import sys
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "tools" / "sigport"))

from peimg import Image  # noqa: E402
from sides import merged  # noqa: E402
from sigdb_check import Resolver  # noqa: E402

FEATURE = "content.loca_tables"
PROBES = ("@content/LocaLookup.tables", "@content/LocaLookup.fallback", "@content/LocaLoad.languages", "@content/LocaLoad.slots")
EXPECTED = {
    "content/loca.language": 0xD8,
    "content/loca.active_slot": 0xE0,
    "content/loca.fallback_slot": 0x90,
    "content/loca.slot_table": 0x20,
    "content/loca.fallback_language": 0x88,
}
NEVER_HELD = ("content.loca", "content.loca_language")  # share LocaLookup and content/loca.language with this feature
LOST = [{"pattern": "DE AD BE EF 11 22 33 44 55 66 77 88"}]
checks = 0


def check(ok, message):
    global checks
    if not ok:
        raise AssertionError(message)
    checks += 1


def descriptors_aside(doc):
    # as sigdb_check.main: an entry with a descriptor and no "find" is named by other patterns' captures
    for name in [n for n, d in doc.get("symbols", {}).items() if isinstance(d, dict) and "sig" in d and "find" not in d]:
        doc.setdefault("sigs", {})[name] = doc["symbols"].pop(name)["sig"]
    return doc


def run(exe):
    sha = hashlib.sha256(exe.read_bytes()).hexdigest()
    record = json.loads((ROOT / "sigdb" / "builds" / "client" / (sha + ".json")).read_text())
    doc = descriptors_aside(merged(ROOT / "sigdb" / "symbols" / "client.json"))
    feature = doc["features"][FEATURE]
    check(set(PROBES) <= set(feature["symbols"]) and set(EXPECTED) <= set(feature["constants"]),
          f"{exe.parent.name}: {FEATURE} lists its four probes and five constants")
    for other, f in doc["features"].items():
        if other != FEATURE:
            check(not set(PROBES) & set(f.get("symbols", [])), f"{exe.parent.name}: {other} lists none of the new probes")
    image = Image(exe)
    symbols, constants, features = Resolver(image, doc).run()
    for name, value in EXPECTED.items():
        got = constants.get(name, {})
        check(got.get("ok") and got.get("value") == value, f"{exe.parent.name}: {name} = {value:#x} (got {got})")
        check(int(record["constants"][name], 16) == value, f"{exe.parent.name}: the build record pins {name}")
    find = symbols.get("content/LocaSlotFind", {})
    check(find.get("ok") and find.get("rva") == int(record["symbols"]["content/LocaSlotFind"], 16),
          f"{exe.parent.name}: LocaSlotFind {find.get('rva', 0):#x} is the record's")
    check(features[FEATURE] and record["features"].get(FEATURE) is True, f"{exe.parent.name}: {FEATURE} on, as recorded")
    for name in NEVER_HELD:
        check(features.get(name), f"{exe.parent.name}: {name} on")
    for probe in PROBES:
        lost = copy.deepcopy(doc)
        lost["symbols"][probe]["find"] = LOST
        _, _, held = Resolver(image, lost).run()
        moved = sorted(n for n in features if n != FEATURE and held.get(n) != features[n])
        check(not held[FEATURE], f"{exe.parent.name}: lost {probe} holds {FEATURE}")
        check(not moved, f"{exe.parent.name}: lost {probe} changes no other feature (changed: {moved})")
    print(f"PASS {exe.parent.name}: pool layout as recorded; each lost probe holds {FEATURE} alone", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, action="append", required=True)
    args = parser.parse_args()
    for exe in args.exe:
        run(exe)
    print(f"loca tables sigdb: {checks} checks passed across {len(args.exe)} static client exes")


if __name__ == "__main__":
    main()
