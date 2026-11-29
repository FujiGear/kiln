#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The maintainer's check of registry view names (dev.32 J1b; docs/kiln/modding/registries/views.md "Names").

An advanced view's name starts as the one Kiln derives from the game's type and is Kiln's from then on. A game update can add
a type of the same short name, rename the type, or a Kiln release can add a registry of that name; any of these would move a
name a mod reads to other data. kiln.content refuses a name two kinds of game data derive (none of them takes it) and names
the views they got instead; this check catches the rest before a release, from two builds' catalogs:

    views_check.py [--root <repo>]                               regmap/views.json alone (tools/check.sh)
    views_check.py [--root <repo>] --old <catalog> --new <catalog>   and the names of a proven build against a new one

A catalog is kiln.registry.view's views_json, which kiln.content writes for each game build to
<game>/kiln/data/content/registry/views-<side>-<exe sha256>.json, again when a Kiln update changes it (Kiln names and type
hashes only, never the game's names).
Errors: a name that names another kind of game data on the new build (pin it to its type in regmap/views.json "types"), a name
the new build refuses or a registry now holds; a malformed alias table. A name whose data is gone is a warning.
Since dev.32 J1d the catalog file also lists each view's variant fields' kinds (a template's components: "lifeTime", ...) with
their type hashes: a kind name that names another type on the new build, or that the new build refuses, is an error too (pin
it in regmap/views.json "kinds"); a kind gone is a warning.
Since the review of J1d a view whose resources come in several parts (the world scene's chunks) lists one entry per part, part k
"<id>.p<k>", and the catalog file says how many parts ("parts"): a change of that between builds is a warning (those ids name the
game's part numbers); an alias-table "ids" row that names a part is an error (a part's id follows its resource's).
"""
import argparse
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
NAME = re.compile(r"^[a-z][A-Za-z0-9]*$")
# a Kiln path: segments with list brackets and (dev.32 J1d) kind selectors ("components[lifeTime].lifeTime")
SEG = r"[a-z][A-Za-z0-9]*(\[([a-z][A-Za-z0-9_]*)?\])*"
PATH = re.compile(r"^" + SEG + r"(\." + SEG + r")*$")
KIND = re.compile(r"^[a-z][A-Za-z0-9_]*$")
PART = re.compile(r"\.p[0-9]+(~[0-9a-f]{8,32})?$")  # a resource part's id: "<id>.p<k>", a clash suffix last (review of J1d)


def fnv1a32(text):
    h = 0x811C9DC5
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


class Result:
    def __init__(self):
        self.errors, self.warnings = [], []


def advanced(catalog):
    return {v["name"]: v.get("type", "") for v in catalog.get("views", []) if v.get("tier") == "advanced"}


def compare(old, new, table, registries):
    """The names of the old build's catalog on the new build's."""
    r = Result()
    a, b = advanced(old), advanced(new)
    pins = {view: "%08x" % fnv1a32(t) for view, t in (table.get("types") or {}).items() if isinstance(t, str)}
    refused = {c["name"]: c for c in new.get("collisions", []) if c.get("refused")}
    refused.update({n: {"name": n, "refused": why} for n, why in (new.get("refused") or {}).items()})
    held = {c["name"] for c in new.get("collisions", []) if c.get("holder") == "registry"} | (set(registries) & set(a))
    for name, h in sorted(a.items()):
        if name in held:
            r.errors.append(f"{name}: a registry now holds the name of the advanced view {name} of the proven build; rename the "
                            f"registry, or tell mod authors the view's data moved to {', '.join(v for c in new.get('collisions', []) if c['name'] == name for v in c.get('views', [])) or 'another name'}")
        elif name in refused:
            r.errors.append(f"{name}: the new build refuses it ({refused[name]['refused']}); pin it in regmap/views.json \"types\" to "
                            f"the type it named on the proven build")
        elif name not in b:
            r.warnings.append(f"{name}: no view of this name on the new build (its game data is gone or was renamed; a rename is "
                              f"pinned in regmap/views.json \"types\")")
        elif b[name] != h and pins.get(name) != b[name]:
            r.errors.append(f"{name}: names another kind of game data on the new build (type {b[name]}, was {h}); pin it in "
                            f"regmap/views.json \"types\" to the type it named")
    # dev.32 J1d: the kinds of each variant field
    kpins = {(view, field, kind): "%08x" % fnv1a32(t) for view, fields in (table.get("kinds") or {}).items() if isinstance(fields, dict)
             for field, kinds in fields.items() if isinstance(kinds, dict) for kind, t in kinds.items() if isinstance(t, str)}
    old_views = {v["name"]: v for v in old.get("views", [])}
    new_views = {v["name"]: v for v in new.get("views", [])}
    for name, ov in sorted(old_views.items()):
        nv = new_views.get(name)
        if not nv or name not in b:
            continue
        for field, kinds in sorted((ov.get("kinds") or {}).items()):
            now = (nv.get("kinds") or {}).get(field)
            refused = ((nv.get("kindsRefused") or {}).get(field) or {})
            if now is None:
                r.warnings.append(f"{name}.{field}: holds no kinds of value on the new build")
                continue
            for kind, h in sorted(kinds.items()):
                if kind in refused:
                    r.errors.append(f"{name}.{field}[{kind}]: the new build refuses it ({refused[kind]}); pin it in regmap/views.json \"kinds\" "
                                    f"to the type it named on the proven build")
                elif kind not in now:
                    r.warnings.append(f"{name}.{field}[{kind}]: no kind of this name on the new build (its type is gone or was renamed; a "
                                      f"rename is pinned in regmap/views.json \"kinds\")")
                elif now[kind] != h and kpins.get((name, field, kind)) != now[kind]:
                    r.errors.append(f"{name}.{field}[{kind}]: names another type on the new build (type {now[kind]}, was {h}); pin it in "
                                    f"regmap/views.json \"kinds\" to the type it named")
    # review of J1d (G3b): a view whose resources come in several parts has an entry per part, "<id>.p<k>" (a world scene's chunks):
    # parts that change between builds move what those ids name (part numbers are the game's; the alias table has no rows for them)
    for name, ov in sorted(old_views.items()):
        nv = new_views.get(name)
        if not nv or name not in b:
            continue
        was, now = ov.get("parts") or 1, nv.get("parts") or 1
        if was != now:
            r.warnings.append(f"{name}: its resources have {now} part(s) on the new build, {was} on the proven one: the ids of its parts "
                              f"(<id>.p<k>) name the game's part numbers, so a mod reading one may read other data now (say so in the "
                              f"release notes)")
    return r


def check_table(table, registries):
    """regmap/views.json as kiln.content's load_aliases reads it, and the names it may not use."""
    errs = []
    if not isinstance(table, dict) or table.get("views") != 1:
        return ["regmap/views.json: \"views\" is not 1"]
    def section(key):  # kiln.content refuses a section that is not an object (the whole table is then unused)
        rows = table.get(key, {})
        if not isinstance(rows, dict):
            errs.append(f"\"{key}\" is not an object")
            return {}
        return rows

    def rows_of(key, view, rows):
        if not isinstance(rows, dict):
            errs.append(f"{key}.{view} is not an object")
            return {}
        return rows

    seen = {}
    for view, t in section("types").items():
        if view in registries:
            errs.append(f"types.{view}: a registry's name is never an advanced view's")
        if not NAME.match(view):
            errs.append(f"types.{view}: not a Kiln view name")
        if not isinstance(t, str) or not t.startswith("keen::"):
            errs.append(f"types.{view}: {t} is not a qualified type name")
        elif t in seen:
            errs.append(f"types.{view}: {t} is pinned twice ({seen[t]}, {view})")
        else:
            seen[t] = view
    for key in ("fields", "removed"):
        for view, rows in section(key).items():
            for field, value in rows_of(key, view, rows).items():
                if not PATH.match(field) or not isinstance(value, str) or not value:
                    errs.append(f"{key}.{view}.{field}: not a Kiln field with a text value")
    for view, fields in section("values").items():
        if view in registries:  # a stable view's values are its schema's: kiln.content never applies such a row
            errs.append(f"values.{view}: a registry's values are its schema's, never the alias table's")
        for field, names in rows_of("values", view, fields).items():
            if not PATH.match(field) or not isinstance(names, dict):
                errs.append(f"values.{view}.{field}: not a Kiln field with its values")
                continue
            games = {}
            for kiln, game in names.items():
                if not NAME.match(kiln) or not isinstance(game, str) or not game:
                    errs.append(f"values.{view}.{field}.{kiln}: not a Kiln value name with the game's value")
                elif game in games:
                    errs.append(f"values.{view}.{field}: two Kiln names for one value of the game ({games[game]}, {kiln})")
                else:
                    games[game] = kiln
    for view, fields in section("kinds").items():  # dev.32 J1d
        if view in registries:
            errs.append(f"kinds.{view}: a registry has no kinds of value")
        for field, kinds in rows_of("kinds", view, fields).items():
            if not PATH.match(field) or not isinstance(kinds, dict):
                errs.append(f"kinds.{view}.{field}: not a Kiln field with its kinds")
                continue
            types = {}
            for kind, t in kinds.items():
                if not KIND.match(kind) or not isinstance(t, str) or not t.startswith("keen::"):
                    errs.append(f"kinds.{view}.{field}.{kind}: not a Kiln kind name with a qualified type name")
                elif t in types:
                    errs.append(f"kinds.{view}.{field}: two Kiln names for one kind of the game ({types[t]}, {kind})")
                else:
                    types[t] = kind
    # review of J1d (G3b): ids name resources by GUID; a resource's parts follow its id ("<id>.p<k>"), never a row of their own
    ids = table.get("ids", {})
    if isinstance(ids, dict):
        for key in ("pinned", "removed"):
            rows = ids.get(key, {})
            for k, val in (rows.items() if isinstance(rows, dict) else []):
                where = f"ids.{key}.{k}"
                view, _, rest = str(k).partition("|")
                if PART.search(rest) or (key == "pinned" and isinstance(val, str) and PART.search(val)):
                    errs.append(f"{where}: names a part of a resource (<id>.p<k>); a part's id follows its resource's: pin the "
                                f"resource's id (\"<view>|<guid>\") instead")
    return [f"regmap/views.json: {e}" for e in errs]


def main(argv=None):
    ap = argparse.ArgumentParser(description="registry view names between two builds' catalogs, and regmap/views.json")
    ap.add_argument("--root", default=str(HERE.parents[1]))
    ap.add_argument("--old")
    ap.add_argument("--new")
    a = ap.parse_args(argv)
    root = Path(a.root)
    table = json.loads((root / "regmap" / "views.json").read_text(encoding="utf-8"))
    registries = {p.stem for p in (root / "schema" / "registry").glob("*.json") if p.stem != "ids.lock"}
    errors = check_table(table, registries)
    warnings = []
    if a.old or a.new:
        if not (a.old and a.new):
            print("views_check: --old and --new go together", file=sys.stderr)
            return 2
        r = compare(json.loads(Path(a.old).read_text(encoding="utf-8")), json.loads(Path(a.new).read_text(encoding="utf-8")), table, registries)
        errors += r.errors
        warnings += r.warnings
    for w in warnings:
        print(f"views_check: warning: {w}", file=sys.stderr)
    for e in errors:
        print(f"views_check: {e}", file=sys.stderr)
    print(f"views_check: {len(errors)} errors, {len(warnings)} warnings")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
