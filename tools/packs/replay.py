#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Replay a build pack: an older release's data plus a pack for new exes reaches the newer release's data, as the core
reads it (docs/kiln/build-packs.md "Replay").

    python3 -I tools/packs/replay.py --base <old release ref> --tree <new ref> \\
        --exe server:<enshrouded_server.exe> --exe client:<enshrouded.exe> [--out DIR] [--json FILE]

The pack is built from --tree for the given exes over --base (buildpack.py build). Then, for each exe (read as data,
never run), sigdb_check's resolver (the core's offline twin) resolves
  A  --base's definitions alone (what the older release finds on the new build),
  B  --base's definitions with the pack's overlay applied (what a core with the pack active loads),
  C  --tree's definitions (what the newer release loads),
and B is compared with C: every feature's state, every symbol (resolved, address) and constant (resolved, value). The
pack's build record and regmap record are compared with --tree's byte for byte (the core and kiln.content read them
whole), and so is the engine profile kiln.engine would read (--base's own of the exe, else the pack's landed copy).
Last, the code-side differences: files outside the data folders that name the exe (its sha256's first 16 hex digits or
its Steam build) in --tree and not in --base, tests left out. A pack cannot carry those; they are the list of what
needs code. The same list at --head (the core that loads the pack, HEAD by default) is what still needs code there.
Exit 0 when B matches C on every exe, 1 when not.
"""
import argparse
import json
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1] / "tools" / "sigport"))
import buildpack as bp  # noqa: E402
from sigdb_check import Resolver  # noqa: E402
from peimg import Image  # noqa: E402

DATA = (":!sigdb", ":!regmap", ":!docs", ":!tools/packs", ":!*.md")
# tests name exes as fixtures; they are no code a pack would have to stand in for
TESTS = (":!**/tests/**", ":!**/test_*", ":!**/*_test.*", ":!**/*.test.*", ":!**/fixtures/**")


def resolve(doc, image):
    doc = json.loads(json.dumps(doc))
    # a descriptor-only entry names a symbol other patterns capture (sigdb_check main does the same)
    for name in [n for n, d in doc.get("symbols", {}).items() if isinstance(d, dict) and "sig" in d and "find" not in d]:
        doc.setdefault("sigs", {})[name] = doc["symbols"].pop(name)["sig"]
    syms, consts, feats = Resolver(image, doc).run()
    return ({n: (r["ok"], r.get("rva")) for n, r in syms.items()},
            {n: (r["ok"], r.get("value") if r["ok"] else None) for n, r in consts.items()}, feats)


def diff(a, b):
    """names whose result differs between two resolver maps"""
    return sorted(n for n in set(a) | set(b) if a.get(n) != b.get(n))


def code_mentions(root, ref, needles):
    """files outside the data folders whose text at `ref` names any of `needles`"""
    out = set()
    for n in needles:
        r = subprocess.run(["git", "-C", str(root), "grep", "-l", "-F", n, ref, "--", "."] + list(DATA) + list(TESTS),
                           capture_output=True, text=True)
        out |= {line.split(":", 1)[1] for line in r.stdout.splitlines() if ":" in line}
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--base", required=True, help="the older release (a git ref)")
    ap.add_argument("--tree", required=True, help="the newer tree (a git ref)")
    ap.add_argument("--exe", action="append", required=True, help="SIDE:PATH of an exe the pack is for (read as data)")
    ap.add_argument("--head", default="HEAD", help="the tree whose core loads the pack (a git ref)")
    ap.add_argument("--repo", default=str(bp.REPO))
    ap.add_argument("--kiln", default="0.2.0-dev.32.15", help="the pack's Kiln range (min = max)")
    ap.add_argument("--created", default=None)
    ap.add_argument("--out", help="write the pack and its entry here")
    ap.add_argument("--json", help="write the comparison here")
    a = ap.parse_args(argv)
    base, tree = bp.Tree(a.repo, a.base), bp.Tree(a.repo, a.tree)
    exes = []
    for spec in a.exe:
        side, _, path = spec.partition(":")
        if side not in bp.SIDES or not Path(path).is_file():
            ap.error(f"--exe {spec}: SIDE:PATH of an existing exe")
        exes.append((side, bp.sha256(Path(path).read_bytes()), Path(path)))
    pack_id, data, entry, manifest = bp.build(tree, [(s, x) for s, x, _ in exes], a.kiln, a.kiln, base=base,
                                              created=a.created, log=lambda m: print("  " + m))
    problems = bp.validate(data, entry=entry, kiln=a.kiln)
    files = bp.read_zip(data)
    print(f"pack {pack_id}: {len(data)} bytes, {len(manifest['files'])} files, parts "
          f"{', '.join(p for p, on in manifest['parts'].items() if on)}; validate: {'ok' if not problems else problems}")
    if a.out:
        out = Path(a.out)
        out.mkdir(parents=True, exist_ok=True)
        (out / f"{pack_id}.zip").write_bytes(data)
        (out / f"{pack_id}.entry.json").write_bytes(bp.canonical(entry))
    head = bp.Tree(a.repo, a.head).commit()
    report = {"pack": pack_id, "base": base.commit(), "tree": tree.commit(), "head": head, "exes": {}, "validate": problems}
    ok = not problems
    for side, sha, path in exes:
        image = Image(str(path))
        defs_base, defs_tree = base.definitions(side), tree.definitions(side)
        over = files.get(bp.OVERLAY.format(side=side))
        defs_pack = bp.apply_overlay(defs_base, json.loads(over)) if over else defs_base
        print(f"{side} {sha[:12]} ({path}): resolving A (base), B (base + pack), C (tree) ...")
        A, B, C = resolve(defs_base, image), resolve(defs_pack, image), resolve(defs_tree, image)
        fa, fb, fc = A[2], B[2], C[2]
        e = {
            "features": {"A_on": sum(fa.values()), "B_on": sum(fb.values()), "C_on": sum(fc.values()), "of": len(fc)},
            "features_B_vs_C": diff(fb, fc), "symbols_B_vs_C": diff(B[0], C[0]), "constants_B_vs_C": diff(B[1], C[1]),
            "features_A_vs_C": diff(fa, fc),
        }
        for part in ("record", "regmap"):
            rel = bp.PARTS[part].format(side=side, sha=sha)
            want = tree.read(rel)
            e[f"{part}_same"] = files.get(rel) == want if want is not None else (rel not in files)
        needles = [sha[:16]]
        steam = next((b.get("steam_build") for b in manifest["builds"] if b["sha256"] == sha), None)
        # the engine profile kiln.engine and ShroudForge read on this exe: --base's own when it has one of the exe (the
        # installer never lands a second), else the pack's landed copy (kiln_manage::buildpacks::land)
        rel = bp.PARTS["engine"].format(side=side, build=steam) if steam else None
        want = tree.read(rel) if rel else None
        had = base.read(rel) if rel else None
        if had is not None and (json.loads(had).get("image") or {}).get("sha256") != sha:
            had = None
        e["engine_same"] = (had if had is not None else files.get(rel)) == want
        if steam:
            needles.append(str(steam))
        root = Path(a.repo)
        in_base = code_mentions(root, a.base, needles)
        e["needs_code"] = sorted(code_mentions(root, a.tree, needles) - in_base)
        e["needs_code_at_head"] = sorted(code_mentions(root, head, needles) - in_base)
        report["exes"][f"{side}:{sha}"] = e
        same = (not (e["features_B_vs_C"] or e["symbols_B_vs_C"] or e["constants_B_vs_C"]) and e["record_same"]
                and e["regmap_same"] and e["engine_same"])
        ok = ok and same
        print(f"  features on: A {e['features']['A_on']}, B {e['features']['B_on']}, C {e['features']['C_on']} of {e['features']['of']}; "
              f"B vs C: {len(e['features_B_vs_C'])} features, {len(e['symbols_B_vs_C'])} symbols, {len(e['constants_B_vs_C'])} constants "
              f"differ; record {'same' if e['record_same'] else 'DIFFERS'}, regmap {'same' if e['regmap_same'] else 'DIFFERS'}, "
              f"engine profile {'same' if e['engine_same'] else 'DIFFERS'}")
        print(f"  A vs C (what the pack changes): {len(e['features_A_vs_C'])} features: {', '.join(e['features_A_vs_C'][:40])}")
        print(f"  needs code (outside the data and tests, names this exe in the tree only): {', '.join(e['needs_code']) or 'nothing'}")
        print(f"  of those, at the head ({head[:8]}): {', '.join(e['needs_code_at_head']) or 'nothing'}")
    if a.json:
        Path(a.json).write_text(json.dumps(report, indent=2) + "\n")
    print("replay: " + ("B matches C on every exe" if ok else "DIFFERENCES"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
