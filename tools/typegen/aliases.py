#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Per-build alias tables of the generated game types (docs/kiln/typegen.md §7).

Mods compile against the Kiln.Game of the SDK, generated from one reference dump (the default dump,
managed/Kiln.Game/Kiln.Game.csproj KilnGameDump). On another game build the host loads the Kiln.Game variant generated
from that build's dump (tools/typegen/build-game.sh), and a mod is refused before it loads when a type, field or enum
value it uses is gone or retyped there (GameLayoutStamps.Check). The alias table of a build says, for those members,
what the build has instead:

  sigdb/typealias/<side>/<exe_sha256>.json       data, written by `draft`, reviewed by hand, checked by `check`

- an alias: the old struct reads (and writes) another component of the build, field by field, each a path in it whose
  type is the old field's type with the same layout (same meaning, same bytes). The variant then holds a struct of the
  old name with the old fields over that component, so the old mod binds and reads the build's values;
- a refusal: no equivalent; the stamp check refuses the mod with the table's reason (which names what to use instead).

    python3 tools/typegen/aliases.py inventory --from <reference dump> --to <dump>
    python3 tools/typegen/aliases.py draft --to <dump> [--from <reference dump>] [--keep <alias table>] --out <file>
    python3 tools/typegen/aliases.py check [--strict] <alias table>... (no argument: every committed table)

Structure only, as the dumps (sigdb/types): names, offsets, kinds, sizes, hashes and our own reasons; never a default
value or an address. The schema (1):

  top:     schema, side, exe_sha256 (the build), from (the reference dump's exe_sha256), storage, types
  storage: dump-form types (sigdb/types schema 2: name, qualifiedName, hash, kind 18, size, align, fields) an alias
           stores into that the build's dump does not hold (a per-entity "Dynamic" component the reflection's component
           list leaves out); the first-use check compares them with the game's live type table like every other type
  types:   { "<reference qualified name>": entry }
  entry:   as (the build's component the struct reads), why (one line), fields { "<old field>": "<path in as>" },
           fallback { template: "<qualified name>", when: "<path in as>" } (optional: where the game itself reads the
           entity's template value of `template` instead of `as` when the `when` field is zero, a read does too; the
           template type has the same fields as `as`),
           refused: "<reason>" (the whole type) or { "<field, method or enum value>": "<reason>" }, where the member
           "*" stands for every member of the type the stamp check refuses that the entry does not name (renumbered
           enum values: a mod has the old numbers compiled in)

A reason is one line (no tab, no newline). `draft` writes "draft: ..." reasons; `check --strict` (the committed tables'
test) refuses them, so every committed reason was written by a person.
"""
import json
import os
import re
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import typegen  # noqa: E402

GenError = typegen.GenError
ALIAS_DIR = os.path.join(ROOT, "sigdb", "typealias")
TOP_KEYS = {"schema", "side", "exe_sha256", "from", "storage", "types"}
ENTRY_KEYS = {"as", "why", "fields", "fallback", "refused"}
FALLBACK_KEYS = {"template", "when"}
PATH = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)*$")
DRAFT = "draft: "


def find_aliases(dump):
    """The committed alias table of the dump's exe, or None."""
    p = os.path.join(ALIAS_DIR, str(dump.get("side")), f"{dump.get('exe_sha256')}.json")
    return p if os.path.isfile(p) else None


def find_dump(sha):
    """The committed dump of an exe (either side), or None."""
    for side in ("server", "client"):
        p = os.path.join(ROOT, "sigdb", "types", side, f"{sha}.json")
        if os.path.isfile(p):
            return p
    return None


def one_line(s):
    return isinstance(s, str) and s.strip() == s and s != "" and "\t" not in s and "\n" not in s and "\r" not in s


class Entry:
    def __init__(self, qn):
        self.qn = qn           # the reference type's qualified name
        self.cs = None         # its C# name (the reference model's)
        self.storage = None    # qualified name of the component it reads on this build (alias), else None
        self.why = None
        self.fields = {}       # old field -> (path, offset, leaf qualified name)
        self.refused_type = None
        self.refused = {}      # member -> reason
        self.fallback = None   # (template qualified name, template short name, when path, when offset, when size)


class Aliases:
    """A checked alias table: the build's model, the reference's, and the entries."""

    def __init__(self, path, model, ref):
        self.path, self.m, self.ref = path, model, ref
        self.storage = {}      # qualified name -> dump-form type (types the build's dump does not hold)
        self.entries = {}      # reference qualified name -> Entry
        self.sha = ""

    # --- the build's types, its dump's and the storage ones ----------------------------------------------------------
    def type(self, qn):
        return self.m.by.get(qn) or self.storage.get(qn)

    def flat(self, qn):
        t = self.type(qn)
        if qn in self.m.flat:
            return self.m.flat[qn]
        return [(f, qn) for f in t["fields"]]  # storage types have no base (checked)

    def resolve(self, storage, path):
        """(offset, leaf qualified name) of a dotted path in a struct of the build, through nested structs."""
        qn, off = storage, 0
        for i, part in enumerate(path.split(".")):
            t = self.type(qn)
            while t is not None and t["kind"] == typegen.K_TYPEDEF:
                t = self.m.by.get(t["inner"])
            if t is None or t["kind"] != typegen.K_STRUCT:
                raise GenError(f"{path}: {'.'.join(path.split('.')[:i]) or storage} is not a struct")
            hit = next((f for f, _ in self.flat(t["qualifiedName"]) if f["name"] == part), None)
            if hit is None:
                raise GenError(f"{path}: {t['qualifiedName']} has no field {part}")
            off += hit["offset"]
            qn = hit["type"]
        return off, qn

    def storage_layout(self, qn):
        if qn in self.m.by:
            return self.m.layout(qn)
        t = self.storage[qn]
        s = f"struct {qn}\nsize {t['size']}\nalign {t['align']}\nbase -\n"
        for f in t["fields"]:
            s += f"field {f['name']} {f['offset']} {f['type']} {self.m.layout(f['type']):016x}\n"
        return typegen.fnv1a64(s)

    def replaced(self):
        """C# names of the build whose type an alias replaces with the reference's shape."""
        return {e.cs for e in self.entries.values() if e.storage}

    def compat_layout(self, e):
        s = f"alias {e.qn}\nfrom {self.ref.d['exe_sha256']}\nstorage {e.storage} {self.storage_layout(e.storage):016x}\n"
        for name, (path, off, leaf) in e.fields.items():
            s += f"field {name} {off} {path} {leaf} {self.m.layout(leaf):016x}\n"
        if e.fallback:
            tq, _, wpath, woff, wsize = e.fallback
            s += f"fallback {tq} {self.m.layout(tq):016x} when {wpath} {woff} {wsize}\n"
        return typegen.fnv1a64(s)


def load(path, model, ref_model=None):
    """Reads and checks an alias table against the build's model (and the reference's, loaded from `from` when not
    given). Raises GenError naming the first problem."""
    where = os.path.basename(path)
    try:
        with open(path, "rb") as f:
            d = json.loads(f.read().decode("utf-8"))
    except (OSError, ValueError) as e:
        raise GenError(f"{path}: not a readable JSON alias table: {e}")

    def bad(at, what):
        raise GenError(f"{where}: {at}: {what}")

    if not isinstance(d, dict):
        bad("(root)", "not an object")
    for k in d:
        if k not in TOP_KEYS:
            bad(k, "key outside schema 1")
    for k in sorted(TOP_KEYS):
        if k not in d:
            bad(k, "missing")
    if d["schema"] != 1 or not typegen.is_int(d["schema"]):
        bad("schema", f"is {d['schema']!r}; this tool reads schema 1")
    if d["side"] != model.d["side"] or d["exe_sha256"] != model.d["exe_sha256"]:
        bad("exe_sha256", f"is the table of {d['side']} {str(d['exe_sha256'])[:12]}, the dump is of {model.d['side']} "
                          f"{model.d['exe_sha256'][:12]}")
    if not isinstance(d["from"], str) or not typegen.SHA.match(d["from"]):
        bad("from", "is not 64 lower-case hex digits")
    if ref_model is None:
        rp = find_dump(d["from"])
        if rp is None:
            bad("from", f"no committed dump sigdb/types/<side>/{d['from']}.json")
        ref_model = typegen.Model(typegen.load_dump(rp), model.root)
    if ref_model.d["exe_sha256"] != d["from"]:
        bad("from", f"names {d['from'][:12]}, the reference given is {ref_model.d['exe_sha256'][:12]}")
    if d["from"] == d["exe_sha256"]:
        bad("from", "is the build itself")
    a = Aliases(path, model, ref_model)
    a.sha = d["exe_sha256"]

    # storage: dump-form structs the build's dump lacks
    if not isinstance(d["storage"], list):
        bad("storage", "is not a list")
    for i, t in enumerate(d["storage"]):
        at = f"storage[{i}]"
        if not isinstance(t, dict):
            bad(at, "is not an object")
        for k in t:
            if k not in typegen.TYPE_KEYS - {"values", "inner"}:
                bad(f"{at}.{k}", "key outside a storage type (a dump struct without a base)")
        for k in ("name", "qualifiedName", "hash", "kind", "size", "align", "fields"):
            if k not in t:
                bad(f"{at}.{k}", "missing")
        qn = t["qualifiedName"]
        if not isinstance(qn, str) or not typegen.QNAME.match(qn) or t["name"] != typegen.qname_tail(qn):
            bad(f"{at}.qualifiedName", f"{qn!r} is not a type name with the name {t.get('name')!r} as its tail")
        if qn in model.by:
            bad(at, f"{qn} is in the dump already")
        if qn in a.storage:
            bad(at, f"{qn} appears twice")
        if not typegen.is_int(t["kind"]) or t["kind"] != typegen.K_STRUCT:
            bad(f"{at}.kind", "a storage type is a struct (18)")
        if not isinstance(t["hash"], str) or not typegen.HASH.match(t["hash"]) or int(t["hash"], 16) != typegen.fnv1a32(qn):
            bad(f"{at}.hash", f"is not FNV-1a-32 of the qualified name (0x{typegen.fnv1a32(qn):08X})")
        if typegen.fnv1a32("keen::ecs::" + t["name"]) != typegen.fnv1a32(qn):
            bad(at, f"kiln.world finds a component by the hash of keen::ecs::{t['name']}: {qn} cannot be reached by name")
        if (not typegen.is_int(t["size"]) or t["size"] < 1 or not typegen.is_int(t["align"])
                or t["align"] not in (1, 2, 4, 8, 16)):
            bad(at, "size or align out of range")
        if not isinstance(t["fields"], list) or not t["fields"]:
            bad(f"{at}.fields", "is not a non-empty list")
        spans, names = [], set()
        for j, f in enumerate(t["fields"]):
            if not isinstance(f, dict) or set(f) != typegen.FIELD_KEYS:
                bad(f"{at}.fields[{j}]", "is not {name, offset, type}")
            if not typegen.IDENT.match(str(f["name"])) or not typegen.is_int(f["offset"]) or f["offset"] < 0:
                bad(f"{at}.fields[{j}]", "bad name or offset")
            if f["name"] in names:
                bad(f"{at}.fields[{j}]", f"field {f['name']} appears twice")
            names.add(f["name"])
            if f["type"] not in model.by:
                bad(f"{at}.fields[{j}].type", f"{f['type']!r} is not a type of the build's dump")
            end = f["offset"] + model.by[f["type"]]["size"]
            if end > t["size"]:
                bad(f"{at}.fields[{j}]", f"ends at {end}, past the struct's {t['size']} bytes")
            spans.append((f["offset"], end, f["name"]))
        spans.sort()
        for x, y in zip(spans, spans[1:]):
            if y[0] < x[1]:
                bad(at, f"fields {x[2]} and {y[2]} overlap")
        a.storage[qn] = t

    if not isinstance(d["types"], dict):
        bad("types", "is not an object")
    for qn, v in d["types"].items():
        at = f"types[{qn}]"
        rt = ref_model.by.get(qn)
        if rt is None or qn not in ref_model.names:
            bad(at, f"{qn} is not a struct, enum or bitmask of the reference dump {d['from'][:12]}")
        if not isinstance(v, dict) or not v:
            bad(at, "is not a non-empty object")
        for k in v:
            if k not in ENTRY_KEYS:
                bad(f"{at}.{k}", "key outside an entry (as, why, fields, refused)")
        e = Entry(qn)
        e.cs = ref_model.names[qn]
        members = ref_members(ref_model, rt)
        if "refused" in v:
            r = v["refused"]
            if isinstance(r, str):
                if not one_line(r):
                    bad(f"{at}.refused", "a reason is one non-empty line without tabs")
                e.refused_type = r
            elif isinstance(r, dict) and r:
                for mname, reason in r.items():
                    if mname != "*" and mname not in members:
                        bad(f"{at}.refused.{mname}", f"{qn} (in the reference) has no field, method or value {mname}")
                    if not one_line(reason):
                        bad(f"{at}.refused.{mname}", "a reason is one non-empty line without tabs")
                    e.refused[mname] = reason
            else:
                bad(f"{at}.refused", "is a reason or a non-empty object of reasons")
        if "as" in v:
            if e.refused_type is not None:
                bad(at, "an aliased type cannot be refused whole")
            if rt["kind"] != typegen.K_STRUCT:
                bad(f"{at}.as", "only a struct can be read through another component")
            s = v["as"]
            st = a.type(s) if isinstance(s, str) else None
            if st is None or st["kind"] != typegen.K_STRUCT:
                bad(f"{at}.as", f"{s!r} is not a struct of the build's dump or of storage")
            if typegen.fnv1a32("keen::ecs::" + st["name"]) != int(st["hash"], 16):
                bad(f"{at}.as", f"kiln.world finds a component by the hash of keen::ecs::{st['name']}: {s} cannot be reached by name")
            for meth in typegen.TABLE_METHODS:
                if meth in members and meth not in e.refused and "*" not in e.refused:
                    bad(at, f"{qn} has the generated method {meth}: an alias cannot provide it, refuse it")
            if not one_line(v.get("why", "")):
                bad(f"{at}.why", "an alias says why in one line")
            e.storage, e.why = s, v["why"]
            fields = v.get("fields")
            if not isinstance(fields, dict) or not fields:
                bad(f"{at}.fields", "an alias maps at least one field")
            spans = []
            for fname, path in fields.items():
                fat = f"{at}.fields.{fname}"
                old = next((f for f, _ in ref_model.flat[qn] if f["name"] == fname), None)
                if old is None:
                    bad(fat, f"{qn} (in the reference) has no field {fname}")
                if fname in e.refused:
                    bad(fat, "is aliased and refused")
                if not isinstance(path, str) or not PATH.match(path):
                    bad(fat, f"{path!r} is not a dotted field path")
                try:
                    off, leaf = a.resolve(s, path)
                except GenError as ex:
                    bad(fat, str(ex))
                want, _ = ref_model.field_type(old["type"])
                have, _ = model.field_type(leaf)
                if want is None or have is None:
                    bad(fat, "a raw byte buffer cannot be aliased")
                if want != have or ref_model.layout(old["type"]) != model.layout(leaf):
                    bad(fat, f"{path} is {leaf} ({have}), the old field is {old['type']} ({want}): not the same kind and "
                             f"bytes, so reads and writes would differ; refuse it")
                end = off + model.by[leaf]["size"]
                spans.append((off, end, fname))
                e.fields[fname] = (path, off, leaf)
            spans.sort()
            for x, y in zip(spans, spans[1:]):
                if y[0] < x[1]:
                    bad(at, f"fields {x[2]} and {y[2]} overlap in {s}")
            if "fallback" in v:
                fb = v["fallback"]
                if not isinstance(fb, dict) or set(fb) != FALLBACK_KEYS:
                    bad(f"{at}.fallback", "is {template, when}")
                tq = fb["template"]
                tt = model.by.get(tq) if isinstance(tq, str) else None
                if tt is None or tt["kind"] != typegen.K_STRUCT:
                    bad(f"{at}.fallback.template", f"{tq!r} is not a struct of the build's dump")
                if typegen.fnv1a32("keen::ecs::" + tt["name"]) != int(tt["hash"], 16):
                    bad(f"{at}.fallback.template", f"kiln.world finds a component by the hash of keen::ecs::{tt['name']}")
                mine = [(f["name"], f["offset"], f["type"]) for f, _ in a.flat(s)]
                theirs = [(f["name"], f["offset"], f["type"]) for f, _ in model.flat[tq]]
                if tt["size"] != st["size"] or mine != theirs:
                    bad(f"{at}.fallback.template", f"{tq} is not laid out as {s} (the fallback reads the same struct from "
                                                   f"the template): {theirs} against {mine}")
                if not isinstance(fb["when"], str) or not PATH.match(fb["when"]):
                    bad(f"{at}.fallback.when", f"{fb['when']!r} is not a dotted field path")
                try:
                    woff, wleaf = a.resolve(s, fb["when"])
                except GenError as ex:
                    bad(f"{at}.fallback.when", str(ex))
                wsize = model.by[wleaf]["size"]
                if wsize > 8:
                    bad(f"{at}.fallback.when", f"{fb['when']} is {wsize} bytes; a zero test takes a field of up to 8")
                e.fallback = (tq, tt["name"], fb["when"], woff, wsize)
            for f, _ in ref_model.flat[qn]:
                if f["name"] not in e.fields and f["name"] not in e.refused and "*" not in e.refused:
                    bad(at, f"{qn}.{f['name']} is neither aliased nor refused (an aliased struct accounts for every field)")
            # the build's own type of that C# name goes; nothing of the build may name it
            mine = next((q for q, c in model.names.items() if c == e.cs), None)
            if mine is not None:
                for t in model.d["types"]:
                    refs = [f["type"] for f in t.get("fields", [])] + ([t["inner"]] if "inner" in t else [])
                    if mine in refs and t["qualifiedName"] != mine:
                        bad(at, f"{t['qualifiedName']} names {mine}, which the alias would replace")
        elif "why" in v or "fields" in v or "fallback" in v:
            bad(at, "why, fields and fallback belong to an alias (as)")
        if e.storage is None and e.refused_type is None and not e.refused:
            bad(at, "says nothing (no alias, no refusal)")
        a.entries[qn] = e
    return a


def ref_members(ref_model, t):
    """The members of a reference type a stamp can name: a struct's fields (bases included) and generated methods, an
    enum's or bitmask's values."""
    k = t["kind"]
    if k == typegen.K_STRUCT:
        out = {f["name"] for f, _ in ref_model.flat[t["qualifiedName"]]}
        flat = ref_model.flat[t["qualifiedName"]]
        if len(flat) == 1 and flat[0][0]["offset"] == 0 and ref_model.by[flat[0][0]["type"]]["size"] == t["size"]:
            out.add("op_Implicit")
        if ref_model.attribute_value(t):
            out.add("get_Values")
        return out
    if k == typegen.K_ENUM:
        return {v["name"] for v in t["values"]}
    if 13 <= k <= 16:
        return {v["name"] for v in ref_model.by[t["inner"]]["values"]}
    return set()


# --- the inventory: what GameLayoutStamps.Check would refuse ---------------------------------------------------------

def parse_table(text):
    t = {}
    for line in text.split("\n"):
        if not line or line.startswith("//") or line.startswith("kiln.game.layouts"):
            continue
        p = line.split("\t")
        if p[0] == "R":
            continue
        e = {"k": p[0], "layout": p[2], "qn": p[3]}
        if p[0] == "S":
            e["role"] = p[5]
            e["m"] = {}
            for m in p[6:]:
                at, c = m.index("@"), m.index(":")
                e["m"][m[:at]] = m[c + 1:]
        else:
            e["v"] = {}
            for m in p[6:]:
                q = m.index("=")
                e["v"][m[:q]] = int(m[q + 1:])
        t[p[1]] = e
    return t


def table_of(model):
    return model.emit()[2]


def inventory(ref_model, model):
    """Every member of the reference's layout table the stamp check refuses against the build's own (alias-free)
    table: (kind, reference qualified name, member or None, detail)."""
    old, new = parse_table(table_of(ref_model)), parse_table(table_of(model))
    rows = []
    for cs, e in sorted(old.items()):
        qn = e["qn"]
        x = new.get(cs)
        if x is None:
            rows.append(("type-gone", qn, None, ""))
            continue
        if e["layout"] == x["layout"]:
            continue
        if e["k"] == "S":
            if x["k"] != "S":
                rows.append(("not-struct", qn, None, ""))
                continue
            if e["role"] != x["role"]:
                rows.append(("role", qn, None, f"{e['role']} -> {x['role']}"))
            for f, ty in e["m"].items():
                if f not in x["m"]:
                    rows.append(("member-gone", qn, f, ty))
                elif x["m"][f] != ty:
                    rows.append(("member-retyped", qn, f, f"{ty} -> {x['m'][f]}"))
        else:
            if "v" not in x:
                rows.append(("not-enum", qn, None, ""))
                continue
            for v, val in e["v"].items():
                if v not in x["v"]:
                    rows.append(("value-gone", qn, v, str(val)))
                elif x["v"][v] != val:
                    rows.append(("value-changed", qn, v, f"{val} -> {x['v'][v]}"))
    return rows


def covered(a, row):
    kind, qn, member, _ = row
    e = a.entries.get(qn)
    if e is None:
        return False
    if e.refused_type is not None:
        return True
    if member is None:
        # a whole type: gone or another kind/role; an alias stands in for it
        return e.storage is not None
    return member in e.refused or member in e.fields or "*" in e.refused


def coverage(a):
    """The inventory rows the table does not cover."""
    return [r for r in inventory(a.ref, a.m) if not covered(a, r)]


def default_reason(row, build):
    kind, qn, member, detail = row
    if kind == "type-gone":
        return f"{DRAFT}the game removed {qn} in build {build}; nothing in its reflection replaces it"
    if kind == "member-gone":
        return f"{DRAFT}the game removed {qn}.{member} in build {build}"
    if kind == "member-retyped":
        return f"{DRAFT}{qn}.{member} changed type ({detail}) in build {build}"
    if kind == "value-gone":
        return f"{DRAFT}the game removed {qn}.{member} in build {build}"
    if kind == "value-changed":
        return f"{DRAFT}{qn}.{member} was renumbered ({detail}) in build {build}"
    return f"{DRAFT}{qn}: {kind} {detail} in build {build}"


def draft(ref_model, model, keep=None):
    """An alias table refusing every inventory row with a draft reason, keeping what `keep` (a table) says."""
    build = f"{model.d['side']} {model.d['exe_sha256'][:8]}"
    out = {"schema": 1, "side": model.d["side"], "exe_sha256": model.d["exe_sha256"], "from": ref_model.d["exe_sha256"],
           "storage": [], "types": {}}
    if keep is not None:
        with open(keep, encoding="utf-8") as f:
            k = json.load(f)
        out["storage"] = k.get("storage", [])
        out["types"] = k.get("types", {})
    for row in inventory(ref_model, model):
        kind, qn, member, _ = row
        e = out["types"].setdefault(qn, {})
        if isinstance(e.get("refused"), str):
            continue
        if member is None:
            if "as" not in e:
                e["refused"] = default_reason(row, build)
            continue
        if member in e.get("fields", {}):
            continue
        r = e.setdefault("refused", {})
        if isinstance(r, dict):
            r.setdefault(member, default_reason(row, build))
    out["types"] = dict(sorted(out["types"].items()))
    return out


def dump_json(d):
    return json.dumps(d, indent=1, ensure_ascii=False) + "\n"


def committed():
    if not os.path.isdir(ALIAS_DIR):
        return []
    out = []
    for side in sorted(os.listdir(ALIAS_DIR)):
        p = os.path.join(ALIAS_DIR, side)
        if os.path.isdir(p):
            out += [os.path.join(p, f) for f in sorted(os.listdir(p)) if f.endswith(".json")]
    return out


def check_file(path, strict):
    """Problems of one table (empty: fine)."""
    side, name = os.path.basename(os.path.dirname(path)), os.path.basename(path)
    dp = os.path.join(ROOT, "sigdb", "types", side, name)
    if not os.path.isfile(dp):
        return [f"{name}: no dump sigdb/types/{side}/{name} for this table"]
    try:
        m = typegen.Model(typegen.load_dump(dp), "Ecs")
        a = load(path, m)
    except GenError as e:
        return [str(e)]
    probs = [f"{name}: {k} {qn}{'.' + mem if mem else ''} ({det}) is neither aliased nor refused"
             for k, qn, mem, det in coverage(a)]
    if strict:
        for e in a.entries.values():
            for r in ([e.refused_type] if e.refused_type else []) + list(e.refused.values()) + ([e.why] if e.why else []):
                if r.startswith(DRAFT):
                    probs.append(f"{name}: {e.qn}: a draft reason was not reviewed: {r}")
    return probs


def main(argv):
    import argparse
    ap = argparse.ArgumentParser(prog="aliases.py")
    sub = ap.add_subparsers(dest="cmd", required=True)
    i = sub.add_parser("inventory", help="what the stamp check refuses on a build, for mods built against a reference")
    i.add_argument("--from", dest="ref", required=True)
    i.add_argument("--to", required=True)
    d = sub.add_parser("draft", help="a draft alias table refusing every inventory row (keeps a reviewed one's entries)")
    d.add_argument("--from", dest="ref")
    d.add_argument("--to", required=True)
    d.add_argument("--keep")
    d.add_argument("--out", required=True)
    c = sub.add_parser("check", help="schema, references, kinds and coverage of alias tables")
    c.add_argument("--strict", action="store_true", help="also refuse draft reasons (the committed tables' test)")
    c.add_argument("tables", nargs="*")
    a = ap.parse_args(argv)
    try:
        if a.cmd == "inventory":
            ref = typegen.Model(typegen.load_dump(a.ref), "Ecs")
            m = typegen.Model(typegen.load_dump(a.to), "Ecs")
            rows = inventory(ref, m)
            for k, qn, mem, det in rows:
                print("\t".join([k, qn, mem or "-", det]))
            from collections import Counter
            print("# " + ", ".join(f"{k} {n}" for k, n in sorted(Counter(r[0] for r in rows).items())) +
                  f"; {len(rows)} in all", file=sys.stderr)
            return 0
        if a.cmd == "draft":
            m = typegen.Model(typegen.load_dump(a.to), "Ecs")
            rp = a.ref
            if rp is None:
                if a.keep is None:
                    raise GenError("--from or --keep (whose 'from' names the reference) is needed")
                with open(a.keep, encoding="utf-8") as f:
                    rp = find_dump(json.load(f)["from"])
            ref = typegen.Model(typegen.load_dump(rp), "Ecs")
            text = dump_json(draft(ref, m, a.keep))
            with open(a.out, "w", encoding="utf-8", newline="\n") as f:
                f.write(text)
            print(f"aliases: wrote {a.out}")
            return 0
        tables = a.tables or committed()
        probs = []
        for t in tables:
            probs += check_file(t, a.strict)
        for p in probs:
            print(f"aliases: {p}", file=sys.stderr)
        print(f"aliases: {len(tables)} table(s), {len(probs)} problem(s)")
        return 1 if probs else 0
    except GenError as e:
        print(f"aliases: error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
