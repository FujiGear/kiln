#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""combat_xp_static.py <exe>...: the static half of enabling kiln-set's combat_xp catalog entry on a game build
(docs/kiln/set.md "Lab tests"; the lab half is xp_probe.cpp + setxplab/). Reads the exes only, never runs them.

The pattern and anchors are the catalog's as written: the xp entry's sigdb names and anchor offsets from
native/plugins/set/src/contracts.cpp, their patterns from sigdb/symbols/server.d/set.json (since 0.2.0-dev.32.14). Per exe: TimeDateStamp (what GetGameBuild() reports and the catalog lists), every match of the
pattern in every section (the catalog needs exactly one, in .text), the three anchors, the body up to the last anchor
disassembled (capstone) with every rip-relative operand resolved to its section and loaded value, a leaf check (no
call, no jump out, no memory write, no push/pop/lock), every direct reference to the entry (call/jmp/jcc rel32) in
.text, rip-relative leas of the entry (a function pointer taken) and 8-byte absolute pointers to it (an indirect caller).
Then, pairwise: the raw bytes that differ, and the instruction lists with rip operands replaced by the bytes they load
and branch targets written relative to the entry (IDENTICAL = the same code apart from where it and its constants sit).
The one call site of each exe is disassembled (0x90 bytes before, 0x180 after) with branch targets relative to the
site, and compared pairwise the same way (calls into other code that moved are listed).
The last line is the verdict: every exe has one .text match with matching anchors, a leaf body, one direct caller and
no pointer taken, and every body pair is IDENTICAL.

  python3 -I native/plugins/set/tests/lab/combat_xp_static.py <old server exe> <new server exe> [<client exe> ...]
Needs python3-capstone (5.x). Exit 0: the verdict holds; 1: it does not; 2: could not run.
"""
import hashlib, os, re, struct, sys

try:
    import capstone
except ImportError:
    print("needs capstone (python3 -m pip install capstone)")
    sys.exit(2)

HERE = os.path.dirname(os.path.abspath(__file__))
CONTRACTS = os.path.join(HERE, "..", "..", "src", "contracts.cpp")
SIGDB = os.path.join(HERE, "..", "..", "..", "..", "..", "sigdb", "symbols", "server.d", "set.json")


def catalog_xp(path=CONTRACTS, sigdb=SIGDB):
    """the combat_xp entry: its function's sigdb pattern and [(anchor offset, the anchor name's pattern)]"""
    import json
    src = open(path, encoding="utf-8").read()
    names = json.load(open(sigdb, encoding="utf-8"))["symbols"]
    m = re.search(r'"qualified/set\.combat_xp",\s*"([^"]+)",\s*xpAnchors', src)
    a = re.search(r"static const std::vector<Anchor> xpAnchors = \{(.*?)\};", src, re.S)
    if not m or not a or m.group(1) not in names:
        raise SystemExit("contracts.cpp has no combat_xp entry / xpAnchors, or set.json lacks its name")
    pattern = names[m.group(1)]["find"][0]["pattern"]
    anchors = []
    for o, size, n in re.findall(r'\{\s*(0x[0-9A-Fa-f]+)\s*,\s*(\d+)\s*,\s*"([^"]+)"\s*\}', a.group(1)):
        text = names[n]["find"][0]["pattern"]
        if len(text.split()) != int(size):
            raise SystemExit(f"contracts.cpp: anchor {n} covers {size} bytes, set.json's pattern {len(text.split())}")
        anchors.append((int(o, 16), text))
    return pattern, anchors


XP, XPA = catalog_xp()
END = max(o + len(b.split()) for o, b in XPA)


def rx(p):
    return re.compile(b"".join(b"." if t == "??" else re.escape(bytes([int(t, 16)])) for t in p.split()), re.S)


class PE:
    def __init__(self, path):
        self.path = path
        self.d = d = open(path, "rb").read()
        o = struct.unpack_from("<I", d, 0x3C)[0]
        self.ts = struct.unpack_from("<I", d, o + 8)[0]
        n = struct.unpack_from("<H", d, o + 6)[0]
        opt = struct.unpack_from("<H", d, o + 20)[0]
        self.base = struct.unpack_from("<Q", d, o + 24 + 24)[0]
        self.secs = []
        for i in range(n):
            s = o + 24 + opt + 40 * i
            name = d[s:s + 8].rstrip(b"\0").decode()
            vs, va, rs, rp = struct.unpack_from("<IIII", d, s + 8)
            self.secs.append((name, va, vs, rp, rs))

    def sec(self, rva):
        for name, va, vs, rp, rs in self.secs:
            if va <= rva < va + max(vs, rs):
                return name, rp + (rva - va) if rva - va < rs else None
        return None, None

    def read(self, rva, n):
        name, off = self.sec(rva)
        return self.d[off:off + n] if off is not None else None

    def text(self):
        return next(s for s in self.secs if s[0] == ".text")


def disasm(pe, rva, n):
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md.detail = True
    return list(md.disasm(pe.read(rva, n), rva))


def rip_targets(ins):
    out = []
    for op in ins.operands:
        if op.type == capstone.x86.X86_OP_MEM and op.mem.base == capstone.x86.X86_REG_RIP:
            out.append((ins.address + ins.size + op.mem.disp, op.size))
    return out


def loaded(pe, tgt, size):
    b = pe.read(tgt, size)
    if b is None:
        return "?"
    if size == 4:
        return f"f32 {struct.unpack('<f', b)[0]!r} (0x{b[::-1].hex()})"
    if size == 8:
        return f"f64 {struct.unpack('<d', b)[0]!r} (0x{b[::-1].hex()})"
    if size == 16:
        return "xmm " + " ".join(repr(x) for x in struct.unpack("<4f", b)) + f" (0x{b.hex()})"
    return b.hex()


def norm(pe, ins, origin=None):
    """the instruction with each rip-relative operand replaced by the bytes it loads, and (origin set) a branch/call
    immediate written relative to origin (the function's entry, or the call site), so code that only moved compares equal"""
    t = f"{ins.mnemonic} {ins.op_str}"
    for tgt, size in rip_targets(ins):
        sec, _ = pe.sec(tgt)
        b = pe.read(tgt, max(size, 8) if ins.mnemonic == "lea" else size) if sec == ".rdata" else None
        t = re.sub(r"\[rip [+-] 0x[0-9a-f]+\]", f"[={b.hex()}]" if b is not None else f"[{sec} global]", t, count=1)
    g = set(ins.groups)
    if origin is not None and (capstone.CS_GRP_JUMP in g or capstone.CS_GRP_CALL in g):
        for op in ins.operands:
            if op.type == capstone.x86.X86_OP_IMM:
                t = f"{ins.mnemonic} @{op.imm - origin:+#x}"
    return t


def callers(pe, fn):
    name, va, vs, rp, rs = pe.text()
    d = pe.d
    out = []
    for op in (0xE8, 0xE9):
        for m in re.finditer(bytes([op]), d[rp:rp + rs]):
            i = m.start()
            if i + 5 > rs:
                continue
            rel = struct.unpack_from("<i", d, rp + i + 1)[0]
            if va + i + 5 + rel == fn:
                out.append(("call" if op == 0xE8 else "jmp", va + i))
    # 0F 8x rel32 conditional jumps
    for m in re.finditer(rb"\x0f[\x80-\x8f]", d[rp:rp + rs]):
        i = m.start()
        rel = struct.unpack_from("<i", d, rp + i + 2)[0]
        if va + i + 6 + rel == fn:
            out.append(("jcc", va + i))
    return out


def abs_refs(pe, fn):
    pat = struct.pack("<Q", pe.base + fn)
    out = []
    for name, va, vs, rp, rs in pe.secs:
        for m in re.finditer(re.escape(pat), pe.d[rp:rp + rs]):
            out.append((name, va + m.start()))
    # rip-relative lea/mov to the entry from anywhere in .text (a function pointer taken)
    return out


def lea_refs(pe, fn):
    name, va, vs, rp, rs = pe.text()
    d = pe.d
    out = []
    for m in re.finditer(rb"[\x48\x4c]\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]", d[rp:rp + rs]):
        i = m.start()
        rel = struct.unpack_from("<i", d, rp + i + 3)[0]
        if va + i + 7 + rel == fn:
            out.append(va + i)
    return out


def report(pe):
    print(f"== {pe.path}\n   sha256 {hashlib.sha256(pe.d).hexdigest()}\n   TimeDateStamp {pe.ts} (GetGameBuild)  ImageBase {pe.base:#x}")
    hits = []
    for name, va, vs, rp, rs in pe.secs:
        for m in rx(XP).finditer(pe.d, rp, rp + rs):
            hits.append((name, m.start() - rp + va))
    print(f"   combat_xp pattern: {len(hits)} match(es) in all sections: " + ", ".join(f"{n} {r:#x}" for n, r in hits))
    if len(hits) != 1 or hits[0][0] != ".text":
        FAILS.append(f"{pe.ts}: {len(hits)} pattern matches (one in .text needed)")
        return None
    fn = hits[0][1]
    body = pe.read(fn, END)
    anchors = [body[a:a + len(b.split())] == bytes.fromhex(b.replace(" ", "")) for a, b in XPA]
    print(f"   anchors: " + ", ".join(f"+{a:#x} {b} {'ok' if ok else 'DIFFERS'}" for (a, b), ok in zip(XPA, anchors)))
    if not all(anchors):
        FAILS.append(f"{pe.ts}: an anchor differs")
    print(f"   body 0..{END:#x} sha1 {hashlib.sha1(body).hexdigest()}; next bytes after the ret: {pe.read(fn + END, 8).hex()}")
    ins = disasm(pe, fn, END - 1)
    print(f"   {len(ins)} instructions to the ret at +{ins[-1].address - fn:#x} ({ins[-1].mnemonic})")
    branch_out = []
    for i in ins:
        g = set(i.groups)
        if capstone.CS_GRP_CALL in g:
            branch_out.append(f"call at +{i.address - fn:#x}")
        if capstone.CS_GRP_JUMP in g:
            for op in i.operands:
                if op.type == capstone.x86.X86_OP_IMM and not (fn <= op.imm < fn + END):
                    branch_out.append(f"jump out at +{i.address - fn:#x} to {op.imm:#x}")
                if op.type != capstone.x86.X86_OP_IMM:
                    branch_out.append(f"indirect jump at +{i.address - fn:#x}")
        for op in i.operands:
            if op.type == capstone.x86.X86_OP_MEM and op.access & capstone.CS_AC_WRITE:
                branch_out.append(f"memory write at +{i.address - fn:#x}: {i.mnemonic} {i.op_str}")
        if i.mnemonic in ("push", "pop", "lock", "xchg") or i.mnemonic.startswith("lock"):
            branch_out.append(f"{i.mnemonic} at +{i.address - fn:#x}")
    print(f"   leaf check (calls, jumps out, memory writes, push/pop/lock): {branch_out or 'none'}")
    if branch_out or ins[-1].mnemonic != "ret":
        FAILS.append(f"{pe.ts}: not a leaf ending in ret at the last anchor")
    for i in ins:
        for tgt, size in rip_targets(i):
            print(f"   rip operand at +{i.address - fn:#x} {i.mnemonic} {i.op_str} -> {tgt:#x} ({pe.sec(tgt)[0]}) = {loaded(pe, tgt, size)}")
    cs = callers(pe, fn)
    print(f"   direct references to the entry in .text: {len(cs)}: " + ", ".join(f"{k} at {a:#x}" for k, a in cs))
    leas, ptrs = lea_refs(pe, fn), abs_refs(pe, fn)
    print(f"   rip-relative lea of the entry (function pointer taken): {leas or 'none'}")
    print(f"   8-byte absolute pointers to the entry: {ptrs or 'none'}")
    if len(cs) != 1 or cs[0][0] != "call" or leas or ptrs:
        FAILS.append(f"{pe.ts}: not exactly one direct call and no pointer taken")
    return fn, ins, cs


def caller_site(pe, at, before=0x90, after=0x40):
    """the instructions around a call site: disassemble from a point that syncs (try offsets until at lands)"""
    for back in range(before, before + 16):
        ins = disasm(pe, at - back, back + after)
        if any(i.address == at for i in ins):
            return ins
    return disasm(pe, at, after)


FAILS = []


def main(paths):
    if not paths:
        print(__doc__)
        return 2
    print(f"catalog (contracts.cpp): pattern {XP}\n  anchors {XPA}, body 0..{END:#x}")
    pes = [PE(p) for p in paths]
    res = {}
    for pe in pes:
        r = report(pe)
        if r:
            res[pe.path] = (pe, r)
    print("\n== bodies compared (rip operands replaced by the bytes they load)")
    ks = list(res)
    for a in range(len(ks)):
        for b in range(a + 1, len(ks)):
            pa, (fa, ia, _) = res[ks[a]]
            pb, (fb, ib, _) = res[ks[b]]
            raw_a, raw_b = pa.read(fa, END), pb.read(fb, END)
            diff_bytes = [i for i in range(END) if raw_a[i] != raw_b[i]]
            na = [norm(pa, i, fa) for i in ia]
            nb = [norm(pb, i, fb) for i in ib]
            same = na == nb
            print(f"   {pa.ts} vs {pb.ts}: raw bytes differ at {len(diff_bytes)} offset(s) "
                  f"{[hex(x) for x in diff_bytes]}; normalised instruction lists {'IDENTICAL' if same else 'DIFFER'} "
                  f"({len(na)} vs {len(nb)})")
            if not same:
                FAILS.append(f"{pa.ts} vs {pb.ts}: the bodies differ")
                for x, y in zip(na, nb):
                    if x != y:
                        print(f"      {x}  |  {y}")
    print("\n== call sites (caller contract); branch/call targets relative to the call site; calls into other code")
    print("   are shown as @offset, so a moved callee differs in the number only (listed as such below)")
    sites = {}
    for k in ks:
        pe, (fn, ins, cs) = res[k]
        for kind, at in cs:
            ws = caller_site(pe, at, 0x90, 0x180)
            sites[pe.ts] = (pe, at, ws)
            print(f"   -- {pe.ts} {kind} at {at:#x} ({len(ws)} instructions)")
            for i in ws:
                mark = ">>" if i.address == at else "  "
                print(f"   {mark} {i.address - at:+#06x}: {norm(pe, i, at)}")
    ts = list(sites)
    def shape(t):
        return re.sub(r"@[+-]0x[0-9a-f]+", "@callee", t)
    for a in range(len(ts)):
        for b in range(a + 1, len(ts)):
            pa, aa, wa = sites[ts[a]]
            pb, ab, wb = sites[ts[b]]
            # align on the call site
            ia = next(n for n, i in enumerate(wa) if i.address == aa)
            ib = next(n for n, i in enumerate(wb) if i.address == ab)
            k0 = min(ia, ib)
            xa = [norm(pa, i, aa) for i in wa[ia - k0:]]
            xb = [norm(pb, i, ab) for i in wb[ib - k0:]]
            n = min(len(xa), len(xb))
            exact = sum(x == y for x, y in zip(xa[:n], xb[:n]))
            shaped = sum(shape(x) == shape(y) for x, y in zip(xa[:n], xb[:n]))
            print(f"   call sites {ts[a]} vs {ts[b]}: {n} aligned instructions, {exact} identical, {shaped} identical "
                  f"once out-of-window branch/call targets are ignored")
            for x, y in zip(xa[:n], xb[:n]):
                if x != y:
                    print(f"      {'moved callee ' if shape(x) == shape(y) else 'DIFFERS '}{x}  |  {y}")
    print("\nverdict: " + ("HOLDS: one .text match, anchors, a leaf, one direct caller, identical bodies on every exe"
                           if not FAILS and len(res) == len(pes) else "DOES NOT HOLD: " + "; ".join(FAILS)))
    return 0 if not FAILS and len(res) == len(pes) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
