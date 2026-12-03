#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""sigport's conservative qualification stage (since 0.2.0-dev.32.14).

Writes proposed record/legacy qualification entries, test-table rows and qual-proof.txt, never live definitions.
Usage: python3 -I tools/sigport/qualify.py --report PORT/report.json --defs TREE/client.json --cache CACHE -o OUT
The cache is read ONLY through the study's restricted unpickler, for candidate mappings, not proof decisions.
"""
import argparse
import ast
import copy
import datetime
import difflib
import json
import pprint
import sys
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from exeinfo import Exe, sha256, parse_imports
from identical import BodyProof, owner, section, displacement_width
from loadpkl import load as restricted_load
from peimg import Image
from sides import merged, compose
from defs import Editor, new_overlay
from sigdb_check import Resolver, parse, WIDTH


class ProofImage:
    """Fresh bytes and .pdata bounds. A poisoned cache cannot shorten the body being proved."""
    def __init__(self, path, cache):
        self.path, self.sha = str(path), sha256(path)
        self.image = Image(path)
        self.img, self.base, self.sections = self.image.img, self.image.base, self.image.sections
        self.funcs = Exe._pdata(self)
        with open(path, 'rb') as fh:
            self.imports = parse_imports(self.image, fh.read(0x1000))
        self._leaves()
        # Missing caches simply mean fewer proposed function pairs. Never create or update a cache here.
        p = Path(cache) / f'{self.sha}.v3.pkl' if cache else None
        cached = restricted_load(p) if p and p.is_file() else {}
        if not isinstance(cached, dict) or not isinstance(cached.get('feat', {}), dict):
            raise ValueError(f'invalid sigport cache fields: {p}')
        self.hints = cached.get('feat', {})

    def _leaves(self):
        """Recover bounded leaf CFGs only from reachable direct calls, never from cached function extents.

        Every conditional successor is decoded. Unbounded/overlapping code, invalid instructions, indirect switches
        and instruction-interior targets refuse the leaf. Indirect import thunks have a known terminal transfer.
        """
        import capstone
        cs = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
        tlo, thi = self.image.text_va, self.image.text_va + len(self.image.text)
        roots = dict(self.funcs)
        seeds = set()
        def walk(start, ranges=None):
            todo, insns, calls = [start], {}, set()
            def inside(a):
                return any(b <= a < e for b, e in ranges) if ranges else start <= a < min(start+0x1000, thi)
            while todo:
                a = todo.pop()
                while a not in insns:
                    if not inside(a) or len(insns) > 50000:
                        return None, calls
                    hit = next(cs.disasm_lite(self.img[a:min(a+15, thi)], a, count=1), None)
                    if not hit:
                        return None, calls
                    _, size, m, o = hit
                    if not inside(a+size-1):
                        return None, calls
                    insns[a] = size
                    direct = o.startswith('0x') and (m == 'call' or m.startswith('j'))
                    target = int(o, 16) if direct else None
                    if m == 'call' and target is not None:
                        calls.add(target)
                    if m == 'jmp':
                        if target is None:
                            # Only an import thunk is a proven terminal indirect transfer on a leaf.
                            if ranges is None and '[rip ' not in o:
                                return None, calls
                        elif inside(target):
                            todo.append(target)
                        else:
                            calls.add(target)
                        break
                    if m.startswith('j') or m.startswith('loop'):
                        if target is None:
                            return None, calls
                        if inside(target):
                            todo.append(target)
                        else:
                            calls.add(target)
                    if m in ('ret', 'retf', 'int3', 'ud2'):
                        break
                    a += size
            parts = []
            for a, size in sorted(insns.items()):
                if parts and a < parts[-1][1]:
                    return None, calls
                if parts and a == parts[-1][1]:
                    parts[-1] = (parts[-1][0], a+size)
                else:
                    parts.append((a, a+size))
            return parts, calls
        for f, rs in roots.items():
            _, calls = walk(f, rs)
            seeds.update(calls)
        seen, leaves = set(), {}
        while seeds:
            f = seeds.pop()
            if f in seen or not tlo <= f < thi or owner(self, f) is not None:
                continue
            seen.add(f)
            rs, calls = walk(f)
            if rs and not any(owner(self, b) is not None or owner(self, e-1) is not None for b, e in rs):
                leaves[f] = rs
                seeds.update(calls - seen)
        # Shared tails are valid code but not unique leaf bounds. Refuse every overlapping inferred root.
        spans = sorted((b, e, f) for f, rs in leaves.items() for b, e in rs)
        overlapping = set()
        high, prev = -1, None
        for b, e, f in spans:
            if b < high and f != prev:
                overlapping.update((f, prev))
            if e > high:
                high, prev = e, f
        self.funcs.update({f: rs for f, rs in leaves.items() if f not in overlapping})
        for k in ('_proof_ranges', '_proof_starts'):
            if hasattr(self, k):
                delattr(self, k)


def value(v):
    return int(v, 16) if isinstance(v, str) else v


def candidate_map(old, new, syms_old, syms_new):
    """Reciprocal-unique hints plus independently resolved named addresses. Conflicts are not broken by priority."""
    pairs = defaultdict(set)
    a, b = defaultdict(list), defaultdict(list)
    for exe, out in ((old, a), (new, b)):
        for f, hint in exe.hints.items():
            if f in exe.funcs and isinstance(hint, dict) and isinstance(hint.get('hash'), bytes):
                out[hint['hash']].append(f)
            elif f in exe.funcs and isinstance(hint, dict) and isinstance(hint.get('hash'), str):
                out[hint['hash']].append(f)
    for h in a.keys() & b.keys():
        if len(a[h]) == len(b[h]) == 1:
            pairs[a[h][0]].add(b[h][0])
    for n, r in syms_old.items():
        s = syms_new.get(n, {})
        if r.get('ok') and s.get('ok') and 'rva' in r and 'rva' in s:
            fo, fn = owner(old, r['rva']), owner(new, s['rva'])
            if fo is not None and fn is not None and r['rva']-fo == s['rva']-fn:
                pairs[fo].add(fn)
    inverse = defaultdict(set)
    for x, ys in pairs.items():
        for y in ys:
            inverse[y].add(x)
    return ({x: next(iter(ys)) for x, ys in pairs.items() if len(ys) == 1 and len(inverse[next(iter(ys))]) == 1},
            pairs, inverse)


class Stage:
    def __init__(self, old, new, doc):
        self.old, self.new, self.doc = old, new, doc
        self.os, self.oc, self.of = Resolver(old.image, copy.deepcopy(doc)).run()
        self.ns, self.nc, self.nf = Resolver(new.image, copy.deepcopy(doc)).run()
        self.mapping, self.map_proposals, self.proposal_inverse = candidate_map(old, new, self.os, self.ns)
        self.body = BodyProof(old, new, self.mapping)
        self.body.mapping = self.mapping
        self.body.ambiguous.update(x for x, ys in self.map_proposals.items()
                                   if len(ys) != 1 or any(len(self.proposal_inverse[y]) != 1 for y in ys))
        self.discovered = set()
        self.map_inverse = {b: a for a, b in self.mapping.items()}
        self.proven = {}
        self.relocations = defaultdict(set)
        self.inverse = defaultdict(set)
        self.rows = {}

    def discover_calls(self, fo, fn):
        """Propose callee pairs from corresponding raw call sites, then prove their full bodies below.

        This is candidate discovery, not a relaxation of the proof: non-relocation bytes at the site must agree,
        every callee must later pass BodyProof, and a conflicting proposal poisons the mapping and its callers.
        No cached hash or unmatched branch address is accepted as an identity decision.
        """
        import capstone
        from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_REG_RIP
        todo = [(fo, fn)]
        cs = self.body.cs
        while todo:
            x, y = todo.pop()
            if (x, y) in self.discovered:
                continue
            self.discovered.add((x, y))
            ro, rn = self.old.funcs.get(x, []), self.new.funcs.get(y, [])
            if not ro or [(a-x, b-x) for a, b in ro] != [(a-y, b-y) for a, b in rn]:
                continue
            for (bo, eo), (bn, en) in zip(ro, rn):
                a, b = bo, bn
                while a < eo:
                    i = next(cs.disasm(self.old.img[a:min(a+15, eo)], a, count=1), None)
                    j = next(cs.disasm(self.new.img[b:min(b+15, en)], b, count=1), None)
                    if i is None or j is None or i.size != j.size or i.mnemonic != j.mnemonic:
                        break
                    mask = set()
                    branch = i.mnemonic == 'call' or i.group(capstone.CS_GRP_JUMP)
                    direct = branch and i.operands and j.operands and i.operands[0].type == j.operands[0].type == X86_OP_IMM
                    if direct and i.imm_size == j.imm_size == 4 and i.imm_offset == j.imm_offset:
                        mask.update(range(i.imm_offset, i.imm_offset+4))
                    if any(o.type == X86_OP_MEM and o.mem.base == X86_REG_RIP for o in i.operands) and \
                            any(o.type == X86_OP_MEM and o.mem.base == X86_REG_RIP for o in j.operands) and \
                            displacement_width(i) == displacement_width(j) == 4 and i.disp_offset == j.disp_offset:
                        mask.update(range(i.disp_offset, i.disp_offset+4))
                    aa, bb = bytearray(i.bytes), bytearray(j.bytes)
                    for k in mask:
                        aa[k] = bb[k] = 0
                    if aa != bb:
                        break
                    if direct:
                        tx, ty = i.operands[0].imm, j.operands[0].imm
                        ox, oy = owner(self.old, tx), owner(self.new, ty)
                        if ox is not None and oy is not None and tx-ox == ty-oy and (ox, oy) != (x, y):
                            self.map_proposals[ox].add(oy)
                            self.proposal_inverse[oy].add(ox)
                            if len(self.map_proposals[ox]) != 1 or len(self.proposal_inverse[oy]) != 1:
                                self.body.ambiguous.add(ox)
                                self.body.ambiguous.update(self.proposal_inverse[oy])
                            elif ox not in self.body.ambiguous and ox not in self.mapping:
                                self.mapping[ox] = oy
                                self.map_inverse[oy] = ox
                            todo.append((ox, oy))
                    a += i.size
                    b += j.size

    def function(self, fo, fn):
        """Prove the direct-call closure too: a changed/unbounded callee is not a harmless target relocation.

        Recursion backedges are deferred until the whole reachable graph has been read; a later failure propagates
        to every caller, including callers already visited through a cycle.
        """
        self.discover_calls(fo, fn)
        if (fo, fn) in self.proven:
            return self.proven[(fo, fn)]
        pending, graph, raw, todo = set(), {}, {}, [(fo, fn)]
        while todo:
            x, y = todo.pop()
            if (x, y) in pending:
                continue
            pending.add((x, y))
            r = self.body.compare(x, y)
            raw[(x, y)] = r
            deps = set()
            if r['identical']:
                for rel in r['relocations']:
                    a, b = value(rel['old']), value(rel['new'])
                    self.relocations[a].add(b)
                    self.inverse[b].add(a)
                    if rel['kind'] != 'branch' or owner(self.old, a) == x:
                        continue
                    ox, oy = owner(self.old, a), owner(self.new, b)
                    if ox is None or oy is None:
                        raw[(x, y)] = dict(r, identical=False, reason='callee has no authoritative .pdata bounds')
                        break
                    deps.add((ox, oy))
                    if (ox, oy) not in pending:
                        todo.append((ox, oy))
            graph[(x, y)] = deps
        bad = {p for p, r in raw.items() if not r['identical']}
        while True:
            add = {p for p, ds in graph.items() if ds & bad} - bad
            if not add:
                break
            bad |= add
        for p, r in raw.items():
            self.proven[p] = dict(r, identical=False, reason='a reachable callee is not identical') \
                if p in bad and r['identical'] else r
        return self.proven[(fo, fn)]

    def symbol(self, name):
        a, b = self.os.get(name, {}), self.ns.get(name, {})
        if not a.get('ok') or not b.get('ok'):
            return False, [f'{name}: unresolved on one or both builds'], []
        pairs = []
        if name.startswith('@'):
            for f in self.doc['symbols'].get(name, {}).get('find', []):
                hits = []
                for exe, syms in ((self.old, self.os), (self.new, self.ns)):
                    scope = f.get('scope')
                    if scope and not syms.get(scope['symbol'], {}).get('ok'):
                        return False, [f'{name}: unresolved scope'], []
                    lo = syms[scope['symbol']]['rva'] if scope else exe.image.text_va
                    hi = min(exe.image.text_va+len(exe.image.text), lo+scope['size']) if scope else \
                        exe.image.text_va+len(exe.image.text)
                    found = list(parse(f['pattern'])[0].finditer(exe.img, lo, hi))
                    if len(found) != 1:
                        return False, [f'{name}: probe strategy has no unique match'], []
                    hits.append(found[0].start())
                pairs.append(tuple(hits))
        elif 'rva' in a and 'rva' in b:
            pairs.append((a['rva'], b['rva']))
        else:
            return False, [f'{name}: no address'], []
        deps, errors = [], []
        for x, y in pairs:
            fo, fn = owner(self.old, x), owner(self.new, y)
            if fo is None or fn is None:
                # A data address does not prove code or an object's extent. It needs separate evidence, not a
                # nearest-start lookup or a guessed byte count.
                errors.append(f'{name}: no authoritative function bounds ({x:#x}->{y:#x})')
                continue
            if x-fo != y-fn:
                errors.append(f'{name}: offset within function changed')
                continue
            deps.append((fo, fn))
            r = self.function(fo, fn)
            if not r['identical']:
                errors.append(f"{name}: {fo:#x}->{fn:#x}: {r['reason']}")
        return not errors and bool(deps), errors, deps

    def feature(self, name, chain=()):
        if name in self.rows:
            return self.rows[name]
        f = self.doc.get('features', {}).get(name)
        if not isinstance(f, dict) or name in chain:
            return {'identical': False, 'reasons': ['missing dependency or feature dependency cycle'], 'functions': []}
        reasons, functions = ([f['external_proof']] if f.get('external_proof') else []), set()
        names = set(f.get('symbols', []))
        constants = set(f.get('constants', []))
        constants.update((baseline_entry(f, self.old.sha) or {}).get('constants', {}))
        constants.update((baseline_entry(f, self.new.sha) or {}).get('constants', {}))
        # A capture's enclosing body is part of the contract even when the feature lists only the constant.
        for n, d in self.doc.get('symbols', {}).items():
            if any(h in constants for st in d.get('find', []) for h, _, _ in parse(st['pattern'])[1]):
                names.add(n)
        for n in sorted(names):
            ok, why, deps = self.symbol(n)
            reasons += why
            functions.update(deps)
        for c in sorted(constants):
            a, b = self.oc.get(c, {}), self.nc.get(c, {})
            if not a.get('ok') or not b.get('ok') or a.get('value') != b.get('value'):
                reasons.append(f'{c}: constant missing or changed')
        for n in f.get('requires', []):
            dep = self.feature(n, chain+(name,))
            if not dep['identical']:
                reasons.append(f'required feature {n} is not identical')
            functions.update(tuple(p) for p in dep['functions'])
        if not functions:
            reasons.append('no function dependency evidence')
        row = {'identical': not reasons, 'reasons': sorted(set(reasons)),
               'functions': [list(p) for p in sorted(functions)],
               'symbols': sorted(names), 'constants': {c: self.nc.get(c, {}).get('value') for c in sorted(constants)}}
        self.rows[name] = row
        return row

    def finish(self):
        # A relocation target cannot split or merge across the proof. Invalidate all affected roots, not merely
        # the function which happened to reveal the disagreement last.
        conflicts = {x for x, ys in self.relocations.items() if len(ys) != 1 or
                     any(len(self.inverse[y]) != 1 for y in ys)}
        bad = {p for p, r in self.body.cache.items() if p[0] in self.body.ambiguous or
               any(value(t['old']) in conflicts or owner(self.old, value(t['old'])) in self.body.ambiguous
                   for t in r['relocations'])}
        changed = True
        while changed:
            changed = False
            for p, r in self.body.cache.items():
                if p not in bad and any((owner(self.old, value(t['old'])), owner(self.new, value(t['new']))) in bad
                                        for t in r['relocations'] if t['kind'] == 'branch'):
                    bad.add(p)
                    changed = True
        self.invalid_pairs = bad
        for row in self.rows.values():
            if any(tuple(p) in bad for p in row['functions']):
                row['identical'] = False
                row['reasons'].append('relocation targets disagree across the dependency closure')


def baseline_entry(feature, sha):
    import re
    q = feature.get('qualification', {})
    if not isinstance(q, dict):
        return None
    builds = q.get('builds', [q] if q.get('exe_sha256') else [])
    if not isinstance(builds, list):
        return None
    # Match parse_qualification in the core: one malformed sibling invalidates the entire legacy table.
    for e in builds:
        if not isinstance(e, dict) or not isinstance(e.get('exe_sha256'), str) or \
                not re.fullmatch(r'[0-9a-f]{64}', e['exe_sha256']):
            return None
        pins = e.get('constants', {})
        if not isinstance(pins, dict) or any(type(v) is not int or not -(1 << 63) <= v < (1 << 63)
                                             for v in pins.values()):
            return None
    rows = [e for e in builds if e.get('exe_sha256') == sha]
    return rows[0] if len(rows) == 1 else None


def qualification_outputs(rows, doc, old_sha, new_sha, steam_build, date, baseline_record=None):
    """Pluggable writers: record entries (Q6) and legacy per-feature build-list entries. No runtime bit is flipped."""
    qualified, legacy, holds = {}, {}, []
    record_old = (baseline_record or {}).get('qualified', {})
    for name, row in sorted(rows.items()):
        old = baseline_entry(doc['features'][name], old_sha)
        record = record_old.get(name)
        why = list(row['reasons'])
        # Equal code does not reapprove a contract that the source record explicitly holds.
        dependencies, todo = set(), [name]
        while todo:
            dependency = todo.pop()
            if dependency in dependencies:
                continue
            dependencies.add(dependency)
            todo.extend(doc['features'].get(dependency, {}).get('requires', []))
        for hold in (baseline_record or {}).get('holds', []):
            if hold.get('feature') in dependencies or hold.get('capability') in (name, 'qualified/' + name):
                why.append('source build holds ' + (hold.get('feature') or hold['capability']) + ': ' + hold['reason'])
        if old is None and record is None:
            why.append('source build has no qualification to carry')
        if old and any(row['constants'].get(c) != v for c, v in old.get('constants', {}).items()):
            why.append('source qualification constants differ from measured dependency values')
        target = baseline_entry(doc['features'][name], new_sha)
        if target and any(row['constants'].get(c) != v for c, v in target.get('constants', {}).items()):
            why.append("target definition's measured constants differ; a record cannot override them")
        if record and record.get('with'):
            why.append('peer-build relations require their own proof; not a code relocation')
        if not row['identical'] or why:
            holds.append({'feature': name, 'reason': 'Not identical: ' + '; '.join(why)})
            continue
        qualified[name] = {'level': 'static', 'date': date,
                           'evidence': f'Identical-code proof from {old_sha}; qual-proof.json (relocations only).'}
        if old:
            entry = copy.deepcopy(old)
            entry['exe_sha256'] = new_sha
            if steam_build is not None:
                entry['steam_build'] = steam_build
            if 'constants' in entry:
                entry['constants'] = {c: row['constants'][c] for c in entry['constants']}
            legacy[name] = entry
    return {'qualified': qualified, 'holds': holds}, legacy


def literal(node, env):
    """Read test tables as data. Never import/execute a test file or evaluate arbitrary Python."""
    if isinstance(node, ast.Name) and node.id in env:
        return env[node.id]
    if isinstance(node, ast.Call) and isinstance(node.func, ast.Name) and node.func.id == 'dict' and not node.args:
        if any(kw.arg is None for kw in node.keywords):
            raise ValueError('dictionary unpacking is not a literal pin')
        return {kw.arg: literal(kw.value, env) for kw in node.keywords}
    if isinstance(node, (ast.Tuple, ast.List)):
        vals = [literal(n, env) for n in node.elts]
        return tuple(vals) if isinstance(node, ast.Tuple) else vals
    if isinstance(node, ast.Dict):
        return {literal(k, env): literal(v, env) for k, v in zip(node.keys, node.values)}
    return ast.literal_eval(node)


def test_rows(paths, stage, old_sha, new_sha, old_build, new_build, bindings):
    """Typed rows never infer that an integer is an address merely because it lies inside the image."""
    out = []
    root = Path(__file__).resolve().parents[2]
    for path in sorted(map(Path, paths)):
        tree = ast.parse(path.read_text())
        rel = path.relative_to(root).as_posix() if path.is_relative_to(root) else path.as_posix()
        specs = bindings.get('tables', {}).get(rel, {})
        used = sorted({n.value for n in ast.walk(tree) if isinstance(n, ast.Constant) and isinstance(n.value, str)
                       and n.value in stage.doc.get('features', {})})
        for name in used:
            stage.feature(name)
        env = {}
        for node in tree.body:
            if not isinstance(node, ast.Assign) or len(node.targets) != 1 or not isinstance(node.targets[0], ast.Name):
                continue
            name = node.targets[0].id
            try:
                data = literal(node.value, env)
            except (ValueError, TypeError, KeyError, SyntaxError):
                if any(isinstance(n, ast.Constant) and n.value in (old_sha, old_sha[:8]) for n in ast.walk(node.value)):
                    out.append({'file': str(path), 'table': name, 'key': new_sha, 'features': used,
                                'status': 'held', 'reason': 'unsupported literal table; no test code was executed'})
                continue
            env[name] = data
            if not isinstance(data, dict):
                continue
            key = old_sha if old_sha in data else old_sha[:8] if old_sha[:8] in data else None
            if key is None:
                continue
            row = {'file': str(path), 'table': name, 'key': new_sha if len(key) == 64 else new_sha[:8],
                   'features': used, 'status': 'held'}
            try:
                def label(v, typed=False):
                    if not isinstance(v, str) or '0x' in v.lower() or '[' in v or ']' in v:
                        raise ValueError('instruction operand text needs an explicit new measurement')
                    if old_build and new_build and str(old_build) in v:
                        if not typed:
                            raise ValueError('build-number text needs an explicit label binding')
                        return v.replace(str(old_build), str(new_build))
                    return v
                spec = specs.get(name, {})
                kind, old_value = spec.get('kind'), data[key]
                if kind == 'steam-build':
                    if type(old_value) is not int or old_value != old_build or type(new_build) is not int:
                        raise ValueError('identity table does not match the supplied old/new Steam build metadata')
                    row.update(status='proven', scope='build-identity', value=new_build)
                elif kind == 'sites':
                    names = env.get(spec['symbols']) if isinstance(spec.get('symbols'), str) else spec.get('symbols')
                    if not isinstance(names, (list, tuple)) or not names or not isinstance(old_value, (list, tuple)) or len(old_value) != 2 \
                            or not isinstance(old_value[1], (list, tuple)) or len(names) != len(old_value[1]):
                        raise ValueError('sites binding requires (label, named-symbol pin sequence)')
                    pins, funcs = [], set()
                    for symbol, pin in zip(names, old_value[1]):
                        a, b = stage.os.get(symbol, {}), stage.ns.get(symbol, {})
                        if not a.get('ok') or not b.get('ok') or type(pin) is not int or a.get('rva') != pin or 'rva' not in b:
                            raise ValueError(f'{symbol}: old pin disagrees with its explicitly bound symbol, or new symbol is unresolved')
                        fo, fn = owner(stage.old, pin), owner(stage.new, b['rva'])
                        if fo is None or fn is None or pin-fo != b['rva']-fn:
                            raise ValueError(f'{symbol}: pin has no matching function/offset proof')
                        stage.discover_calls(fo, fn)
                        body = stage.body.compare(fo, fn)
                        if fo in stage.body.ambiguous or not body['identical']:
                            raise ValueError(f'{symbol}: enclosing function is not byte-identical')
                        for rel in body['relocations']:
                            a_target, b_target = value(rel['old']), value(rel['new'])
                            stage.relocations[a_target].add(b_target)
                            stage.inverse[b_target].add(a_target)
                        funcs.add((fo, fn))
                        pins.append(b['rva'])
                    row.update(status='proven', scope='symbol-pins', functions=[list(p) for p in sorted(funcs)],
                               value=(label(old_value[0], typed=True), tuple(pins)))
                elif kind:
                    raise ValueError('unsupported explicit test-table binding kind')
                else:
                    if not used or any(not stage.rows.get(f, {}).get('identical') for f in used):
                        raise ValueError('test dependencies are missing or not identical')
                    def literals(v):
                        if type(v) is int and section(stage.old, v):
                            raise ValueError(f'pin {v:#x} needs an explicit symbol/identity binding; its numeric range is not evidence')
                        if type(v) is int and old_build is not None and v == old_build:
                            # The old build's number, copied unchanged under the new key, would name the wrong build.
                            raise ValueError('build number needs an explicit steam-build binding')
                        if isinstance(v, str):
                            return label(v)
                        if isinstance(v, dict):
                            return {k: literals(x) for k, x in v.items()}
                        if isinstance(v, (list, tuple)):
                            vals = [literals(x) for x in v]
                            return tuple(vals) if isinstance(v, tuple) else vals
                        if v is not None and type(v) not in (bool, int, float):
                            raise ValueError(f'unsupported test pin type {type(v).__name__}; an explicit binding is required')
                        if type(v) is float:
                            import math
                            if not math.isfinite(v):
                                raise ValueError('nonfinite test pin needs an explicit binding')
                        return v
                    row.update(status='proven', scope='feature-literals', value=literals(old_value))
            except (ValueError, KeyError, TypeError) as e:
                row['reason'] = str(e)
            out.append(row)
    return out


def legacy_patch(defs, entries):
    """Text-preserving proposal for today's qualification lists; a client never patches server definitions."""
    defs = Path(defs)
    root, side = defs.parent, defs.stem
    doc = merged(defs)
    main = json.loads(defs.read_text())
    destinations = {n: defs.name for n in main.get('features', {})}
    for name, part, _ in compose(side, root):
        destinations.update({n: f'{side}.d/{name}' for n in part.get('features', {})})
    editors, before = {}, {}
    for name, entry in sorted(entries.items()):
        rel = destinations[name]
        path = root/rel
        if rel not in editors:
            before[rel] = path.read_text() if path.is_file() else ''
            text = before[rel] or new_overlay(side, f'server.d/{Path(rel).name}', 'sigport qualification proposal')
            editors[rel] = Editor(text)
        ed = editors[rel]
        feature = copy.deepcopy(doc['features'][name])
        q = feature['qualification']
        builds = q.get('builds', [{k: q[k] for k in ('exe_sha256', 'steam_build', 'constants') if k in q}])
        if any(b.get('exe_sha256') == entry['exe_sha256'] for b in builds):
            continue  # a replay never rewrites/reorders a hand qualification already present
        builds = builds + [entry]
        q['builds'] = builds
        parsed = json.loads(ed.text)
        if 'features' not in parsed:
            ed.set(('features',), {})
        ed.set(('features', name), feature)
    patch = []
    for rel, ed in sorted(editors.items()):
        patch.extend(difflib.unified_diff(before[rel].splitlines(True), ed.text.splitlines(True),
                     fromfile=f'a/sigdb/symbols/{rel}' if before[rel] else '/dev/null',
                     tofile=f'b/sigdb/symbols/{rel}'))
    return ''.join(patch)


def write_record(out, side, exe, defs, fragment, steam_build, date, capability_roots=None):
    """The final Q6 writer, through build_record.py's public command contract, in a fixture/output tree only."""
    import build_record
    import contextlib
    import io
    builds = Path(out)/'builds'
    rec = build_record.fresh(side, exe, steam_build=steam_build, symbols_dir=Path(defs).parent, date=date)
    rec = build_record.with_holds(rec, fragment['holds'])
    path = build_record.record_path(side, rec['sha256'], builds)
    build_record.write(path, rec)
    commands, log = [], io.StringIO()
    for name, entry in sorted(fragment['qualified'].items()):
        argv = ['qualify', side, rec['sha256'], name, '--level', entry['level'], '--date', entry['date'],
                '--evidence', entry['evidence'], '--builds', str(builds)]
        for root in capability_roots or []:
            argv += ['--capability-root', str(root)]
        commands.append(argv)
        with contextlib.redirect_stdout(log):
            if build_record.main(argv) != 0:
                raise ValueError(f'build_record.py qualify refused {name}')
    (Path(out)/'qualification-writer.json').write_text(json.dumps(commands, indent=2)+'\n')
    (Path(out)/'qualification-writer.txt').write_text(log.getvalue())


def run(report, defs, cache, out, steam_build=None, old_record=None, tests=(), date=None, writer='both',
        capability_roots=None, table_bindings=None):
    report = json.loads(Path(report).read_text()) if not isinstance(report, dict) else report
    old, new = ProofImage(report['old']['exe'], cache), ProofImage(report['new']['exe'], cache)
    if old.sha != report['old']['sha256'] or new.sha != report['new']['sha256']:
        raise ValueError('report/exe SHA mismatch')
    doc = merged(defs)
    baseline = {}
    if old_record:
        import build_record
        text = Path(old_record).read_text()
        if build_record.qualified_twice(text):
            raise ValueError('source record has a duplicate qualification name or qualified key')
        baseline = json.loads(text)
    if baseline and (baseline.get('sha256') != old.sha or baseline.get('side') != report['side']):
        raise ValueError('source record identity mismatch')
    if baseline and baseline.get('verified') is not True:
        raise ValueError('source record is not verified; no record qualification may be carried')
    if 'qualified' in baseline:
        problems = build_record.qualified_problems(baseline['qualified'], build_record.CapabilityNames(capability_roots))
        if problems:
            raise ValueError('invalid source qualifications: ' + '; '.join(problems))
    if baseline:
        problems = build_record.hold_problems(baseline.get('holds', []),
            build_record.holdable_features(report['side'], Path(defs).parent), build_record.CapabilityNames(capability_roots))
        if problems:
            raise ValueError('invalid source holds: ' + '; '.join(problems))
    specs = json.loads((Path(__file__).with_name('qualification_guards.json')).read_text())['guards']
    record_only = set(baseline.get('qualified', {})) - set(doc.get('features', {}))
    for name in sorted(record_only):
        spec = specs.get(name, {'external_proof': 'no dependency manifest for this record qualification'})
        if 'client' in spec or 'server' in spec:
            spec = spec.get(report['side'], {'external_proof': 'no dependency manifest for this side'})
        doc.setdefault('features', {})[name] = copy.deepcopy(spec)
    stage = Stage(old, new, doc)
    guarded = {n for n, f in doc.get('features', {}).items() if f.get('qualification')}
    guarded |= set(baseline.get('qualified', {})) & set(doc.get('features', {}))
    for n in sorted(guarded):
        stage.feature(n)
    stage.finish()
    # Dependency-only rows are reported, but they do not gain a new guard or a qualification.
    rows = {n: stage.rows[n] for n in sorted(guarded)}
    record, legacy = qualification_outputs(rows, doc, old.sha, new.sha, steam_build,
                                           date or datetime.date.today().isoformat(), baseline)
    bindings = table_bindings if isinstance(table_bindings, dict) else json.loads(
        Path(table_bindings or Path(__file__).with_name('test_tables.json')).read_text())
    if not isinstance(bindings, dict) or bindings.get('format', 1) != 1 or not isinstance(bindings.get('tables'), dict):
        raise ValueError('invalid test-table bindings (format 1, tables object required)')
    if any(not isinstance(t, dict) or any(not isinstance(s, dict) for s in t.values())
           for t in bindings['tables'].values()):
        raise ValueError('invalid test-table bindings (each file and table schema must be an object)')
    tables = test_rows(tests, stage, old.sha, new.sha, baseline.get('steam_build'), steam_build, bindings)
    stage.finish()
    # Test-table discovery can expose additional relocation conflicts. Recompute qualifications afterward.
    record, legacy = qualification_outputs(rows, doc, old.sha, new.sha, steam_build,
                                           date or datetime.date.today().isoformat(), baseline)
    for t in tables:
        invalid = False
        if t['status'] == 'proven' and t.get('scope') == 'symbol-pins':
            invalid = any(tuple(p) in stage.invalid_pairs or not stage.body.cache[tuple(p)]['identical']
                          for p in t['functions'])
        elif t['status'] == 'proven' and t.get('scope') != 'build-identity':
            invalid = any(not stage.rows.get(f, {}).get('identical') for f in t['features'])
        if invalid:
            t.update(status='held', reason='later dependency evidence invalidated a relocation')
            t.pop('value', None)
    refusals = list(record['holds'])
    # Some legacy guards are asked through core sigdb::qualified, not a "qualified/NAME" literal. Q6's writer
    # intentionally refuses those names. Keep their legacy proposal; never bypass the writer or abort other rows.
    import build_record
    caps = build_record.CapabilityNames(capability_roots)
    adapter_refusals = {}
    for name in list(record['qualified']):
        if not build_record.QUAL_NAME.fullmatch(name) or not caps.asked(name):
            adapter_refusals[name] = 'record writer: name is not supported or no code asks for "qualified/' + name + '"; use the legacy adapter'
            del record['qualified'][name]
    selected = (set(record['qualified']) if writer in ('record', 'both') else set()) | \
               (set(legacy) if writer in ('legacy', 'both') else set())
    for name, row in sorted(rows.items()):
        if name not in selected and not any(h['feature'] == name for h in refusals):
            h = {'feature': name, 'reason': adapter_refusals.get(name, 'selected qualification writer cannot represent this guard')}
            refusals.append(h)
            record['holds'].append(h)
    # Absence of a record qualification already holds it. Do not emit a fake sigdb feature hold for a record-only
    # name: the core would ignore that hold. Keep the reason in the proof instead.
    record['holds'] = [h for h in record['holds'] if h['feature'] not in record_only]
    partial = report.get('summary', {}).get('partial', {})
    if not isinstance(partial, dict):
        raise ValueError('invalid port holds: partial plan is not an object')
    port_holds = partial.get('holds', [])
    problems = build_record.hold_problems(port_holds, build_record.holdable_features(report['side'], Path(defs).parent), caps)
    if problems:
        raise ValueError('invalid port holds: ' + '; '.join(problems))
    merged_holds = {build_record.hold_entry(h): h for h in record['holds']}
    for h in port_holds:
        kind, name = build_record.hold_entry(h)
        # Keep the original object/reason exactly: kilnctl verifies each proposed hold survives marking.
        merged_holds[(kind, name)] = h
        record['qualified'].pop(name, None)
        legacy.pop(name, None)
        selected.discard(name)
        if name in rows and not any(r['feature'] == name for r in refusals):
            refusals.append({'feature': name, 'reason': h['reason']})
    record['holds'] = [h for _, h in sorted(merged_holds.items())]
    proof = {'format': 1, 'side': report['side'], 'old_sha256': old.sha, 'sha256': new.sha,
             'scope': 'declared symbols, capture bodies, required features and direct-call closure; fresh .pdata/leaf CFG bounds',
             'features': rows, 'test_features': {n: r for n, r in sorted(stage.rows.items()) if n not in rows},
             'refusals': refusals, 'port_holds': port_holds,
             'qualified_features': sorted(selected), 'adapter_refusals': adapter_refusals,
             'functions': {f'{a:x}:{b:x}': r for (a, b), r in sorted(stage.proven.items())},
             'pin_functions': {f'{a:x}:{b:x}': stage.body.cache[(a, b)]
                               for a, b in sorted({tuple(p) for t in tables if t['status'] == 'proven'
                                                   for p in t.get('functions', [])})}}
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    def write(name, obj):
        (out/name).write_text(json.dumps(obj, indent=2) + '\n')
    write('qual-proof.json', proof)
    if writer in ('record', 'both'):
        write_record(out, report['side'], new.path, defs, record, steam_build,
                     date or datetime.date.today().isoformat(), capability_roots)
        write('qualifications.record.json', record)
    if writer in ('legacy', 'both'):
        write('qualifications.legacy.json', legacy)
        (out/'qualifications.patch').write_text(legacy_patch(defs, legacy))
    write('test-tables.json', tables)
    lines = [f"# {t['file']!r} ({t['scope']})\n{t['table']}[{t['key']!r}] = {pprint.pformat(t['value'], sort_dicts=False)}"
             for t in tables if t['status'] == 'proven']
    (out/'test-tables.py').write_text('# Proposed pins only; run the original static suite before applying.\n' + '\n\n'.join(lines) + '\n')
    text = [f"Identical-code proof {report['side']}: {old.sha} -> {new.sha}", proof['scope'],
            'No normalized cache hash, skeleton comparison or inferred numeric mask is accepted as proof.']
    for name, r in rows.items():
        held = next((h['reason'] for h in refusals if h['feature'] == name), None)
        text.append(f"{'HELD' if held else 'QUALIFIED'} {name}: {held or 'every dependency identical; source qualification present'}")
    text += [f"PORT HOLD {build_record.hold_entry(h)}: {h['reason']}" for h in port_holds]
    text += [f'RECORD ADAPTER {name}: {why}' for name, why in sorted(adapter_refusals.items())]
    text += [f"TEST {t['status']} {t['file']} {t['table']} ({t.get('scope', 'no proof')}): {t.get('reason', 'row generated')}" for t in tables]
    text.append(f"Qualified {len(selected)}/{len(rows)}; held {len(refusals)}; test rows {len(lines)}/{len(tables)}")
    (out/'qual-proof.txt').write_text('\n'.join(text) + '\n')
    return proof, record, tables


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--report', required=True)
    ap.add_argument('--defs', required=True)
    ap.add_argument('--cache', help='read-only cache directory; omission means named-address candidates only')
    ap.add_argument('--old-record')
    ap.add_argument('--steam-build', type=int)
    ap.add_argument('--test', action='append', default=[], help='static test file to read as data; repeat')
    ap.add_argument('--table-bindings', help='explicit test-table schemas (default: tools/sigport/test_tables.json)')
    ap.add_argument('--writer', choices=['record', 'legacy', 'both'], default='both')
    ap.add_argument('-o', '--out', required=True)
    a = ap.parse_args(argv)
    try:
        proof, rec, tables = run(a.report, a.defs, a.cache, a.out, a.steam_build, a.old_record, a.test,
                                 writer=a.writer, table_bindings=a.table_bindings)
    except (OSError, ValueError, KeyError) as e:
        ap.exit(2, f'qualify: {e}\n')
    print(f"qualify: {len(proof['qualified_features'])} qualified, {len(proof['refusals'])} held, "
          f"{sum(t['status'] == 'proven' for t in tables)} test rows; {Path(a.out)/'qual-proof.txt'}")
    return 0


if __name__ == '__main__':
    sys.exit(main())
