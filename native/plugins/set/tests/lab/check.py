#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""check.py <kiln.log> [--build <link stamp>] [--rva <hex>]: the verdict of kiln-set's combat_xp lab check
(docs/kiln/set.md "Lab tests"; stage.sh puts it into a lab). From one boot's kiln/logs/kiln.log:
  - kiln-set's startup catalog check: "[set] Catalog: combat_xp checked out"
  - kiln-set-labprobe's "ready" line: the entry it found (RVA), the exe's link stamp (--build / --rva compare them)
  - setxplab loaded, every "setxplab: PASS|FAIL" line, and its last line "setxplab done: <n> PASS, <m> FAIL"
  - the probe's rounds as it saw them ("set-labprobe: round ...")
  - settest's PASS/FAIL lines when it ran too (listed; they do not change the verdict)
GREEN: the catalog line, the probe ready (stamp/RVA as given), setxplab done with 0 FAIL and no FAIL line.
Exit 0 GREEN, 1 RED, 2 no log."""
import re
import sys


def main(argv):
    if not argv or argv[0].startswith("-"):
        print(__doc__)
        return 2
    want = {}
    for k, v in zip(argv[1::2], argv[2::2]):
        want[k.lstrip("-")] = v
    try:
        lines = open(argv[0], encoding="utf-8", errors="replace").read().splitlines()
    except OSError as e:
        print(f"no log: {e}")
        return 2
    text = [re.sub(r"^\[[A-Z] [0-9:.]+\] ", "", l) for l in lines]
    why = []

    catalog = [t for t in text if "[set] Catalog: combat_xp" in t]
    print("catalog:  " + (catalog[0] if catalog else "(no line)"))
    if not any("[set] Catalog: combat_xp checked out" in t for t in catalog):
        why.append("kiln-set's catalog did not check combat_xp out")

    ready = [t for t in text if "set-labprobe: ready" in t or "set-labprobe: off" in t or "set-labprobe: inactive" in t]
    print("probe:    " + (ready[0] if ready else "(no line)"))
    m = re.search(r"set-labprobe: ready rva=(0x[0-9a-f]+) build=(\d+)", ready[0]) if ready else None
    if not m:
        why.append("the probe was not ready")
    else:
        if "build" in want and m.group(2) != want["build"]:
            why.append(f"link stamp {m.group(2)}, expected {want['build']}")
        if "rva" in want and int(m.group(1), 16) != int(want["rva"], 16):
            why.append(f"entry {m.group(1)}, expected {want['rva']}")

    loaded = [t for t in text if re.search(r"\[set\] Mod Loaded: setxplab\b", t)]
    print("mod:      " + (loaded[0] if loaded else "(setxplab not loaded)"))
    if not loaded:
        why.append("setxplab did not load")

    checks = [t[t.index("setxplab: "):] for t in text if "[set] setxplab: " in t]
    for c in checks:
        print("  " + c)
    for t in text:
        if "set-labprobe: round" in t:
            print("  " + t[t.index("set-labprobe: "):])
    fails = [c for c in checks if c.startswith("setxplab: FAIL")]
    done = [t for t in text if "[set] setxplab done: " in t]
    d = re.search(r"setxplab done: (\d+) PASS, (\d+) FAIL", done[-1]) if done else None
    print("summary:  " + (done[-1][done[-1].index("setxplab done"):] if done else "(no summary line)"))
    if not d:
        why.append("no 'setxplab done' line")
    elif int(d.group(2)) or fails:
        why.append(f"{len(fails) or d.group(2)} FAIL")

    settest = [t[t.index("[set] ") + 6:] for t in text if re.search(r"\[set\] (PASS|FAIL) ", t)]
    if settest:
        sf = [s for s in settest if s.startswith("FAIL")]
        print(f"settest:  {len(settest) - len(sf)} PASS, {len(sf)} FAIL (not part of the verdict)")
        for s in settest:
            print("  " + s)

    print("verdict:  " + ("GREEN" if not why else "RED: " + "; ".join(why)))
    return 0 if not why else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
