#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Port mod fragment signatures and write exact-exe release override candidates."""
import argparse
import copy
import json
import os
import re
import struct
import sys
from pathlib import Path
from types import SimpleNamespace
from xml.etree import ElementTree

from exeinfo import DEFAULT_CACHE, Exe, norm_token
from matcher import Matcher
from port import MIN_LITERALS, REPO, Porter, review_descriptors, unique_at
from sigdb_check import Resolver, operand_value, parse
from sides import merged


TOKEN = re.compile(r"([0-9A-Fa-f]{2})|\?\??|\{[^\s{}:]+:(?:d8|d16|d32|s32|rel32)\}|[ \t]+")
MOD_ID = re.compile(r"[a-z0-9][a-z0-9._-]{0,63}")
OUTPUT_DIRS = {".cache", ".git", ".out", "bin", "dist", "node_modules", "obj", "target"}


def checked_pattern(text):
    if not isinstance(text, str):
        raise ValueError("pattern must be a string")
    pos, literal = 0, False
    while pos < len(text):
        token = TOKEN.match(text, pos)
        if token is None:
            raise ValueError(f"bad pattern token at column {pos}")
        literal |= token.group(1) is not None
        pos = token.end()
    if not literal:
        raise ValueError("pattern must have a literal byte")
    return parse(text)


def check_strategy(row, owner=None):
    if not isinstance(row, dict) or "pattern" not in row:
        raise ValueError("strategy must provide a pattern")
    offset = row.get("offset", 0)
    if type(offset) is not int or not -(1 << 31) <= offset < (1 << 31):
        raise ValueError("offset must be a signed 32-bit integer")
    _, holes, _ = checked_pattern(row["pattern"])
    if owner and any(not name.startswith(owner + "/") for name, _, _ in holes):
        raise ValueError("override operands must belong to the mod")
    if "scope" in row:
        if owner:
            raise ValueError("override strategies must scan all of .text")
        scope = row["scope"]
        if (not isinstance(scope, dict) or not isinstance(scope.get("symbol"), str)
                or type(scope.get("size")) is not int or scope["size"] <= 0):
            raise ValueError("scope must name a symbol and a positive size")


def author_json(path, manifest=False):
    # The native fragment reader accepts comments. Manifests also allow trailing commas.
    quoted = r'"(?:\\.|[^"\\])*"'
    text = path.read_text(encoding="utf-8-sig")
    text = re.sub(rf'({quoted})|//[^\r\n]*|/\*[\s\S]*?\*/', lambda m: m[1] or ' ', text)
    if manifest:
        text = re.sub(rf'({quoted})|,(\s*[}}\]])', lambda m: m[1] or m[2], text)
    return json.loads(text)


def fragment_id(path, doc):
    root = path.parent.parent
    manifest = root / "kiln.mod.json"
    if manifest.is_file():
        manifest_doc = author_json(manifest, manifest=True)
        if not isinstance(manifest_doc, dict) or not isinstance(manifest_doc.get("id"), str):
            raise ValueError(f"{manifest}: expected a manifest with an ID")
        return manifest_doc["id"]
    owners = {node.text.strip() for project in root.glob("*.csproj")
              for node in ElementTree.parse(project).iter("KilnModId") if node.text and node.text.strip()}
    if len(owners) == 1:
        return owners.pop()
    # SDK projects can use a default ID. The symbol namespace supplies it when all definitions agree.
    owners = {name.lstrip("@").partition("/")[0] for name in doc.get("symbols", {}) if "/" in name}
    if len(owners) == 1:
        return owners.pop()
    raise ValueError("cannot infer the mod ID. Pass --fragment MOD_ID PATH")


def read_fragment(path, side, owner):
    try:
        doc = author_json(path)
        if not isinstance(doc, dict) or type(doc.get("format")) is not int or doc["format"] != 1:
            raise ValueError("expected a format 1 fragment")
        if doc.get("side", side) != side:
            raise ValueError(f"fragment has side {doc['side']!r}; expected {side}")
        if not isinstance(doc.setdefault("symbols", {}), dict):
            raise ValueError("expected a symbols object")
        owner = owner if owner is not None else fragment_id(path, doc)
        if MOD_ID.fullmatch(owner) is None:
            raise ValueError(f"invalid Kiln mod ID {owner!r}")
        for section in ("symbols", "constants", "features", "sigs", "structs"):
            if not isinstance(doc.get(section, {}), dict):
                raise ValueError(f"expected a {section} object")
        for section in ("symbols", "constants", "features", "sigs"):
            for name, entry in doc.get(section, {}).items():
                bare = name.removeprefix("@")
                if not bare.startswith(owner + "/") or bare == owner + "/":
                    raise ValueError(f"{name!r} is outside the {owner}/ namespace")
                if not isinstance(entry, dict):
                    raise ValueError(f"{name}: expected an object")
                if section == "constants":
                    for key in ("value", "min_votes"):
                        if key in entry and type(entry[key]) is not int:
                            raise ValueError(f"{name}: {key} must be an integer")
                if section == "features":
                    for key in ("constants", "symbols"):
                        refs = entry.get(key, [])
                        if not isinstance(refs, list) or not all(isinstance(ref, str) for ref in refs):
                            raise ValueError(f"{name}: {key} must be a list of names")
                if section == "symbols" and "sig" in entry and name in doc.get("sigs", {}):
                    raise ValueError(f"{name}: two sig blocks")
        for name, entry in doc["symbols"].items():
            if "find" not in entry and "sig" in entry:
                doc.setdefault("sigs", {})[name] = entry["sig"]
                continue
            if not isinstance(entry.get("find"), list):
                raise ValueError(f"{name}: expected a find array")
            for row in entry["find"]:
                try:
                    check_strategy(row)
                except ValueError as err:
                    raise ValueError(f"{name}: {err}") from err
        doc["symbols"] = {name: entry for name, entry in doc["symbols"].items() if "find" in entry}
        return owner, doc
    except (OSError, ValueError, ElementTree.ParseError) as err:
        raise ValueError(f"{path}: {err}") from err


def discover(root, side):
    for directory, children, names in os.walk(root):
        children[:] = sorted(name for name in children if name not in OUTPUT_DIRS)
        path = Path(directory)
        if path.name == "sigdb" and f"{side}.json" in names:
            yield path / f"{side}.json"


def collect(roots, explicit, side):
    paths = [(None, path) for root in roots for path in discover(root, side)]
    paths += [(owner, Path(path)) for owner, path in explicit]
    fragments = {}
    for owner, path in paths:
        path = path.resolve()
        owner, doc = read_fragment(path, side, owner)
        existing = fragments.get(owner)
        if existing and existing[0] != path:
            raise ValueError(f"duplicate fragment for {owner}: {existing[0]} and {path}")
        fragments[owner] = path, doc
    if not fragments:
        raise ValueError(f"no {side} fragments found. Use --mods-root or --fragment")
    return fragments


def previous_overrides(root, side, sha):
    path = root / side / f"{sha}.json"
    if not path.is_file():
        return None, {}
    doc = json.loads(path.read_text())
    if (not isinstance(doc, dict) or type(doc.get("format")) is not int or doc["format"] != 1
            or doc.get("side") != side or doc.get("exe_sha256") != sha or not isinstance(doc.get("mods"), dict)):
        raise ValueError(f"{path}: expected format 1 overrides for {side} {sha}")
    return str(path), doc["mods"]


def core_scope_symbols(old, new, fragments, definitions):
    scopes = {row["scope"]["symbol"] for owner, (_, doc) in fragments.items()
              for entry in doc["symbols"].values() for row in entry["find"]
              if "scope" in row and not row["scope"]["symbol"].startswith(owner + "/")}
    if not scopes:
        return {}, {}
    doc = merged(definitions)
    doc["symbols"] = {name: entry for name, entry in doc["symbols"].items() if "find" in entry}
    resolved = []
    for exe in (old, new):
        syms, _, _ = Resolver(exe.image, doc).run()
        resolved.append({name: syms[name] for name in scopes if name in syms})
    return tuple(resolved)


def declarations(doc, owner):
    addresses = set(doc.get("sigs", {}))
    constants = set(doc.get("constants", {}))
    dependencies = {}
    for name, definition in doc["symbols"].items():
        if not name.startswith("@"):
            addresses.add(name)
        for row in definition["find"]:
            if "scope" in row:
                dependencies.setdefault(name, set()).add(row["scope"]["symbol"])
            for operand, kind, _ in parse(row["pattern"])[1]:
                if not operand.startswith(owner + "/"):
                    continue
                if kind == "rel32":
                    addresses.add(operand)
                    if operand != name:
                        dependencies.setdefault(operand, set()).add(name)
                else:
                    constants.add(operand)
    return addresses, constants, dependencies


def operand_contract(holes):
    return {(h, "unsigned" if k in ("d8", "d16", "d32") else k) for h, k, _ in holes}


def operands_agree(exe, hit, holes, doc, resolver):
    seen = {}
    for operand, kind, off in holes:
        branch = kind == "rel32"
        value = operand_value(exe.image, hit + off, kind)
        if seen.setdefault((operand, branch), value) != value:
            return False
        if branch and not exe.is_code(value):
            return False
        if not branch and doc.get("constants", {}).get(operand, {}).get("value", value) != value:
            return False
        votes = resolver.sym_votes if branch else resolver.const_votes
        if any(v != value for v, _ in votes.get(operand, ())):
            return False
    return True


def apply_overrides(exe, parent, owner, doc, overrides):
    """Select only rows the runtime would use. Restoring a scope can revive a shipped strategy or probe."""
    if not isinstance(overrides, dict):
        raise ValueError(f"overrides for {owner} must be an object")
    working = copy.deepcopy(doc)
    addresses, constants, deps = declarations(doc, owner)
    allowed = {}
    for name, rows in overrides.items():
        if name not in addresses or not isinstance(rows, list):
            continue
        for row in rows:
            try:
                check_strategy(row, owner)
            except ValueError as error:
                print(f"mod sigport: ignoring override for {name}: {error}", file=sys.stderr)
                continue
            holes = parse(row["pattern"])[1]
            if any(hole not in (addresses if kind == "rel32" else constants) for hole, kind, _ in holes):
                continue
            replacement = operand_contract(holes)
            original = doc["symbols"].get(name, {}).get("find", [])
            if original and not any(operand_contract(parse(f["pattern"])[1]) <= replacement for f in original):
                continue
            allowed.setdefault(name, []).append(row)
            for operand, kind, _ in holes:
                if kind == "rel32" and operand != name:
                    deps.setdefault(operand, set()).add(name)
    visited = set()
    order = []

    def visit(name):
        if name in visited:
            return
        visited.add(name)
        for needed in sorted(deps.get(name, ())):
            visit(needed)
        if name in allowed:
            order.append(name)

    for name in sorted(allowed):
        visit(name)
    resolver = Resolver(exe.image, working, parent)
    syms, consts, _ = resolver.run()
    for name in order:
        current = syms.get(name, {})
        if current.get("ok") or "disagree" in current.get("error", "") or " vs captured " in current.get("error", ""):
            continue
        for row in allowed[name]:
            rx, holes, _ = parse(row["pattern"])
            hits = resolver.scan(rx, exe.text_lo, exe.text_hi)
            if len(hits) != 1 or not exe.is_code(hits[0] + row.get("offset", 0)):
                continue
            if not operands_agree(exe, hits[0], holes, doc, resolver):
                continue
            candidate = copy.deepcopy(working)
            candidate["symbols"][name] = {"find": [row]}
            next_resolver = Resolver(exe.image, candidate, parent)
            trial, values, _ = next_resolver.run()
            answer = trial.get(name, {})
            if not answer.get("ok") or answer.get("rva") != hits[0] + row.get("offset", 0):
                continue
            if any(not trial.get(h, {}).get("ok") or not exe.is_code(trial[h]["rva"])
                   for h, k, _ in holes if k == "rel32"):
                continue
            if any(not trial.get(h, {}).get("ok") or trial[h]["rva"] != r["rva"]
                   for h, r in syms.items() if r.get("ok") and "rva" in r):
                continue
            if any(not values.get(h, {}).get("ok") or values[h]["value"] != r["value"]
                   for h, r in consts.items() if r.get("ok")):
                continue
            working, resolver, syms, consts = candidate, next_resolver, trial, values
            break
    return working, syms, consts


def prepare(old, old_parent, owner, doc, prior):
    working, syms, _ = apply_overrides(old, old_parent, owner, doc, prior)
    addresses, _, _ = declarations(doc, owner)
    for name in sorted(addresses):
        answer = syms.get(name, {})
        if name in working["symbols"] and not answer.get("source", "").startswith("captured by "):
            continue
        # A rel32-only name has no find strategy of its own. Build a unique old
        # instruction anchor at the resolved target, then port it like any entry.
        rows = working["symbols"].setdefault(name, {"find": []})["find"]
        entry = answer.get("rva")
        if entry is not None and old.is_code(entry):
            instructions = old.disasm(entry, min(entry + 0x200, old.text_hi))
            pattern = Porter.shortest(lambda n: Porter.emit(instructions, {}, n, entry),
                                      [(old, old.text_lo, old.text_hi, entry)], 1, MIN_LITERALS["global"])
            if pattern:
                rows.append({"pattern": pattern})
    return working


def release_strategy(porter, strategy, owner, old_rva, shipped_syms, constants, min_conf):
    if (not strategy.new_pattern or strategy.conf < min_conf
            or strategy.old_hit + strategy.offset != old_rva):
        return None
    s = strategy
    if s.scope:
        s = copy.copy(s)
        s.scope = None
        if not porter.regenerate(s):
            strategy.notes.append("could not regenerate a globally unique override from the scoped strategy")
            return None
    row = {"pattern": s.new_pattern}
    if s.new_offset or "offset" in s.f:
        row["offset"] = s.new_offset
    try:
        check_strategy(row, owner)
    except ValueError as err:
        strategy.notes.append(str(err))
        return None
    rva = s.site + s.new_offset
    if not porter.b.is_code(rva) or not unique_at(porter.b, s.new_pattern, porter.b.text_lo, porter.b.text_hi, s.site):
        strategy.notes.append("override must resolve exactly once at the ported .text site")
        return None
    for name, kind, _, _, value in s.holes_new:
        if kind == "rel32":
            current = shipped_syms.get(name, {})
            if not porter.b.is_code(value) or (current.get("ok") and current.get("rva") != value):
                strategy.notes.append(f"{name}: invalid branch target or disagreement with a shipped symbol")
                return None
        elif constants.get(name, {}).get("value", value) != value:
            strategy.notes.append(f"{name}: operand disagrees with the mod's fixed constant")
            return None
    if "offset" in s.f or s.new_offset or (s.fo is not None and old_rva != s.fo):
        # A mid site can start at byte zero of its pattern. Its instruction and
        # registers are still part of the handler's contract.
        # An unchanged match alone does not carry an offset that points outside the matched bytes.
        new_length = parse(s.new_pattern)[2]
        if s.method != "mapped" and not (0 <= s.offset < s.length and 0 <= s.new_offset < new_length):
            strategy.notes.append("offset is outside the pattern and the hook instruction was not mapped")
            return None
        sites = ((0, s.fo, old_rva), (1, s.fn, rva))
        tokens = []
        for side, fn, at in sites:
            if fn is None:
                break
            instructions = porter.finsns(side, fn)
            i = porter.containing(instructions, at)
            if i is None or instructions[i]["a"] != at:
                break
            tokens.append(norm_token(instructions[i]))
        if len(tokens) != 2 or tokens[0] != tokens[1]:
            strategy.notes.append("hook offset does not point to a corresponding instruction on both exes")
            return None
    return row, rva


def check_candidate_set(porter, new_parent, owner, doc, selected, report):
    """Recheck operand agreement with the selected candidates and the remaining definitions."""
    working = copy.deepcopy(doc)
    for name, rows in selected.items():
        working["symbols"][name] = {"find": rows}
    syms, consts, _ = Resolver(porter.b.image, working, new_parent).run()
    _, actual_syms, actual_consts = apply_overrides(porter.b, new_parent, owner, doc, selected)
    failed = {}
    for name, rows in selected.items():
        row = report[name]
        if syms.get(name, {}).get("rva") != row["new_rva"]:
            failed[name] = syms.get(name, {}).get("error") or "candidate address disagrees with other definitions"
            continue
        if actual_syms.get(name, {}).get("rva") != row["new_rva"]:
            failed[name] = "runtime precedence would resolve a different address or refuse this override"
            continue
        for operand, kind, _ in parse(rows[0]["pattern"])[1]:
            resolved, field = (syms, "rva") if kind == "rel32" else (consts, "value")
            result = resolved.get(operand, {})
            actual = (actual_syms if kind == "rel32" else actual_consts).get(operand, {})
            if (not result.get("ok") or result.get(field) != row["captures"][operand]
                    or not actual.get("ok") or actual.get(field) != row["captures"][operand]):
                failed[name] = f"{operand}: {result.get('error') or 'candidate operand does not resolve as expected'}"
                break
    return failed


def build_candidates(porter, new_parent, owner, doc, min_conf):
    grouped = {}
    branch_evidence = {}
    for strategy in porter.strats:
        grouped.setdefault(strategy.name, []).append(strategy)
        if strategy.new_pattern and strategy.conf >= min_conf:
            for operand, kind, _, _, target in strategy.holes_new:
                if kind == "rel32":
                    branch_evidence.setdefault((operand, strategy.old_values[operand]), set()).add(target)
    selected, report = {}, {}
    shipped_syms, _, _ = Resolver(porter.b.image, doc, new_parent).run()
    addresses, _, _ = declarations(doc, owner)
    for name in sorted(addresses):
        old = porter.old_syms.get(name, {})
        shipped = shipped_syms.get(name, {})
        report[name] = row = {"old_rva": old.get("rva"), "shipped_new_rva": shipped.get("rva"),
                              "new_rva": None, "error": "", "captures": {}}
        matching = []
        if old.get("ok"):
            for s in grouped.get(name, ()):
                candidate = release_strategy(porter, s, owner, old["rva"], shipped_syms,
                                             doc.get("constants", {}), min_conf)
                if candidate:
                    matching.append((*candidate, s))
        if not matching:
            row["error"] = old.get("error") or "no eligible strategy ported at the required confidence"
        elif len({rva for _, rva, _ in matching}) != 1:
            row["error"] = "ported strategies disagree on the target address"
        elif branch_evidence.get((name, old.get("rva")), set()) - {matching[0][1]}:
            row["error"] = "a ported branch operand names a different target address"
        elif shipped.get("ok") and shipped["rva"] != matching[0][1]:
            row["error"] = "the shipped pattern would take precedence at a different address"
        elif shipped.get("error", "").startswith("strategies disagree"):
            row["error"] = shipped["error"]
        else:
            winner, rva, chosen = matching[0]
            selected[name] = [winner]
            row.update(new_rva=rva, captures=chosen.values, method=chosen.method, confidence=round(chosen.conf, 3))
        row["strategies"] = [s.row() for s in grouped.get(name, ())]
    while selected:
        failed = check_candidate_set(porter, new_parent, owner, doc, selected, report)
        if not failed:
            break
        for name, error in failed.items():
            del selected[name]
            report[name].update(new_rva=None, error=error)
    return selected, report


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--side", choices=("client", "server"), required=True)
    ap.add_argument("--old", type=Path, required=True, help="exe on which the fragment or its prior overrides resolve")
    ap.add_argument("--new", type=Path, required=True, help="exe to port to")
    ap.add_argument("--mods-root", type=Path, action="append", default=[], help="discover shipped sigdb fragments below DIR")
    ap.add_argument("--fragment", nargs=2, metavar=("MOD_ID", "PATH"), action="append", default=[],
                    help="use an author's shipped format 1 fragment directly")
    ap.add_argument("--previous-mods", type=Path, default=REPO / "sigdb" / "mods", metavar="DIR",
                    help="look for prior overrides at DIR/<side>/<old exe SHA-256>.json (default: repo sigdb/mods)")
    ap.add_argument("--core-defs", type=Path, help="core definitions for externally scoped strategies (default: repo side)")
    ap.add_argument("--out", type=Path, required=True, help="write the candidate mods tree and review report below DIR")
    ap.add_argument("--cache", type=Path, default=DEFAULT_CACHE)
    ap.add_argument("--min-confidence", type=float, default=0.8)
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args(argv)
    if not 0 < args.min_confidence <= 1:
        ap.error("--min-confidence must be greater than zero and at most one")

    def log(message):
        if not args.quiet:
            print(f"mod sigport: {message}", file=sys.stderr)

    try:
        fragments = collect(args.mods_root, args.fragment, args.side)
        old = Exe(args.old, args.cache, quiet=args.quiet)
        new = Exe(args.new, args.cache, quiet=args.quiet)
        previous, prior = previous_overrides(args.previous_mods, args.side, old.sha)
        definitions = args.core_defs or REPO / "sigdb" / "symbols" / f"{args.side}.json"
        old_parent, new_parent = core_scope_symbols(old, new, fragments, definitions)
        core_structs = None
        matcher = Matcher(old, new, log=log).run()
        overrides, reports = {}, {}
        opts = SimpleNamespace(no_exact=False, no_generalize=False, regenerate_all=False, map_external_offsets=True)
        for owner, (path, doc) in fragments.items():
            log(f"porting {owner} from {path}")
            working = prepare(old, old_parent, owner, doc, prior.get(owner, {}))
            porter = Porter(old, new, SimpleNamespace(doc=working), opts, log, old_parent, new_parent).run(matcher)
            selected, evidence = build_candidates(porter, new_parent, owner, doc, args.min_confidence)
            if selected:
                overrides[owner] = selected
            descriptors = dict(doc.get("sigs", {}))
            descriptors.update({name: d["sig"] for name, d in doc["symbols"].items() if "sig" in d})
            fps, review = {}, []
            if descriptors:
                if core_structs is None:
                    core_structs = merged(definitions).get("structs", {})
                sites = {}
                for name in descriptors:
                    site = sites[name] = {}
                    for side in ("old", "new"):
                        rva = evidence[name][side + "_rva"]
                        site["ok_" + side] = rva is not None
                        site[side] = hex(rva) if rva is not None else None
                fps, review = review_descriptors(descriptors, core_structs | doc.get("structs", {}),
                                                 args.old, args.new, sites, allow_trust=True)
            reports[owner] = {"fragment": str(path), "symbols": evidence, "descriptors": fps, "descriptor_review": review}
        count = sum(len(rows) for rows in overrides.values())
        total = sum(len(report["symbols"]) for report in reports.values())
        output = args.out / "mods" / args.side / f"{new.sha}.json"
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(json.dumps({"format": 1, "side": args.side, "exe_sha256": new.sha, "mods": overrides}, indent=2) + "\n")
        report = {"format": 1, "side": args.side, "old_sha256": old.sha, "new_sha256": new.sha,
                  "previous_overrides": previous, "min_confidence": args.min_confidence, "ported": count,
                  "total": total, "mods": reports}
        (args.out / "mod-port-report.json").write_text(json.dumps(report, indent=2) + "\n")
    except (OSError, ValueError, KeyError, struct.error) as err:
        print(f"mod sigport: {err}", file=sys.stderr)
        return 2
    log(f"{count}/{total} named symbols emitted at {output}")
    return 0 if total and count == total else 1


if __name__ == "__main__":
    sys.exit(main())
