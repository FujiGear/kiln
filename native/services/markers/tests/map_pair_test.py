# SPDX-License-Identifier: MIT
"""kiln.markers' verified build pairs in the build records (catalog.h; since 0.2.0-dev.32.15, before a table in catalog.cpp).

A record's "qualified" entry "markers.map_pair" lists "<client exe sha256>/<catalog sha256>" values: native map icons are
offered only for a client build and catalog its record pairs. This test keeps the records consistent with each other:
  - every value is two lower-case sha256 hex strings;
  - a client's record pairs only itself;
  - every client build a server's record pairs with has a client record that pairs it with the same catalog (else the
    server gives the map to a client whose own catalog check refuses it, or the other way round).
No game files: the records only.

    python3 -I native/services/markers/tests/map_pair_test.py
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
NAME = "markers.map_pair"
VALUE = re.compile(r"([0-9a-f]{64})/([0-9a-f]{64})")


def pairs(side):
    """{exe sha256: [values]} of the records of `side` that qualify the pair."""
    out = {}
    for f in sorted((ROOT / "sigdb" / "builds" / side).glob("*.json")):
        rec = json.loads(f.read_text())
        entry = (rec.get("qualified") or {}).get(NAME)
        if entry is not None:
            out[rec["sha256"]] = list(entry.get("with") or [])
    return out


def main():
    bad = []
    clients, servers = pairs("client"), pairs("server")
    if not clients or not servers:
        bad.append(f"{len(clients)} client and {len(servers)} server record(s) qualify {NAME}: the reader no longer finds them")
    for side, recs in (("client", clients), ("server", servers)):
        for sha, values in recs.items():
            if not values:
                bad.append(f"{side} {sha[:12]}: qualifies {NAME} with no value (pairs nothing)")
            for v in values:
                m = VALUE.fullmatch(v)
                if not m:
                    bad.append(f"{side} {sha[:12]}: {v!r} is not <client exe sha256>/<catalog sha256>")
                elif side == "client" and m[1] != sha:
                    bad.append(f"client {sha[:12]}: pairs another client build {m[1][:12]} (a client's record pairs itself)")
                elif side == "server" and v not in clients.get(m[1], []):
                    bad.append(f"server {sha[:12]}: pairs client {m[1][:12]} with catalog {m[2][:12]}, which that client's record "
                               "does not pair")
    for sha, values in clients.items():
        print(f"client {sha[:12]}: {len(values)} pair(s)")
    for sha, values in servers.items():
        print(f"server {sha[:12]}: {len(values)} client build(s)")
    for b in bad:
        print(f"FAIL {b}")
    print("markers-map-pair-test: " + ("FAILED" if bad else "passed"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
