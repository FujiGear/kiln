#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""game-values: no game value compiled into Kiln's game-binding code (modular gates study, section 2; owner 12-01).

Every game value comes from the running build: sigdb (captured per build: symbols, constants, patterns) or kiln.types by
name (kiln_game_enum.hpp: enum values, struct field offsets and sizes from the game's reflection). A value written into
the code (a struct offset or size, an enum number, an exact list of build hashes or link stamps, a byte pattern outside
sigdb) breaks silently on the next game update: 12-01's DynamicAggro size, ItemInfo offsets, exact-SHA lists, enum
numbers and terraform prologues did.

This lint scans the code paths that bind game memory (SCOPE below: native core services, native services and plugins,
ShroudLink's Rust, the managed services and Kiln.Game; tests, cook tools, the C ABI headers and generated files left
out) for literals that look like such values. Kinds:
  offset  a displacement into game memory: `p + 0x104`, `p[0x104]`, `rd32(d + 8)`, `rd<uint32_t>(info, 0x674)`,
          `.add(0xa0)`, `i * 0x1b0`
  layout  a named offset/size/stride constant, a game-struct size check (static_assert(sizeof(X) == 0x..)), a byte
          buffer sized for a game struct (`uint8_t s[0x68]`)
  enum    a number where the line (or the comment right above a constant) names one of the game's enums (the names
          come from the committed reflection dumps, sigdb/types/<side>/*.json) or a keen::/ecs:: type: a constant, a
          comparison, an enumerator, a bare argument (`f(x, 0x38 /* PlayerInputType: none */)`)
  build   an exe SHA-256, a link time stamp or a game build id in code
  bytes   a byte pattern outside sigdb: four or more byte literals in a row ("\\x48\\x8b.." or {0x48, 0x8b, ..}), or an
          IDA-style pattern string ("48 8B ?? 05")
An enum body or a constant list spread over several lines is judged by its opening line and the comment above it; a
run of constant declarations with no blank line between them is judged with the comments above all of them (a heading
over the block).
Comments and the text of string literals are not scanned (a comment or a message naming an offset is documentation);
the SHA-256 and "\\x.." patterns are, being strings. Hashes and sentinels of 8 or more hex digits are not offsets.

A hit passes when it is exempted, by either:
  - an annotation:  `// kiln-game-value: <source or reason>`  on the line, or on a comment line right above the
    statement. It covers that statement: a declaration or call over several lines up to its `;` (a whole byte array),
    an enum up to its closing brace, one row of a table, and of a block statement only its head (`if (..) {`, not the
    block). The text starts with one of ANNOTATION_FORMS:
      sigdb <name>          the value is checked against (or only names) sigdb's per-build capture <name>
      kiln.types <name>     ... against kiln.types' <Type.field> / <Enum.Name> on the running build
      record <field>        ... against a build record field (sigdb/builds)
      not a game value: ..  Kiln's own number (an x86 encoding Kiln emits, a file format Kiln owns, a test vector)
      kept: ..              a reviewed game value that stays, and why (say who reviewed it)
  - or a row of tools/gate/game_values.tsv (the allowlist): path, kind, literal, count, reason. The count is how many
    times that literal of that kind may appear in that file; one more is a finding. A row with kind, literal and count
    "*" exempts the whole file (reason "not a game value: .." or "kept: ..", not "pending"). The reason starts with one of ALLOW_REASONS:
    "pending <proposed source>" (the 12-01 inventory: still to move), "not a game value: ..", "kept: ..".
Rows whose literal is now found fewer times than the count are listed as stale (not a finding).

  python3 -I tools/gate/game_values.py [--root <repo>] [--warn] [--list] [--json <out>] [paths...]
Exit 0: passed (or --warn); 1: a new game value without an exemption, or a malformed row/annotation; 2: could not run.
The last line is the result. tools/check.sh runs it as the "values" stage: it blocks by default (owner 12-01);
KILN_GAME_VALUES_WARN=1 downgrades the stage to a warning for an emergency hotfix (the findings are still printed).
"""
import argparse
import collections
import json
import os
import re
import subprocess
import sys

# The code paths that bind game memory. (prefix, extensions); then EXCLUDE drops paths that do not.
SCOPE = (
    ('native/core/src/', ('.cpp', '.h', '.hpp', '.c', '.inl')),
    ('native/core/abi/kiln_game_', ('.hpp', '.h')),
    ('native/services/', ('.cpp', '.h', '.hpp', '.c', '.inl')),
    ('native/plugins/', ('.cpp', '.h', '.hpp', '.c', '.inl', '.rs')),
    ('managed/services/', ('.cs',)),
    ('managed/Kiln.Game/', ('.cs',)),
)
EXCLUDE = re.compile(
    r'(^|/)(tests?|third_party|spikes|samples|cook|Generated|bin|obj)/|_test\.(cpp|h|hpp|rs)$|(^|/)tests?\.rs$|'
    r'\.g\.(cs|h|hpp)$|\.gen\.cs$|(^|/)build\.rs$')
KINDS = ('offset', 'layout', 'enum', 'build', 'bytes')
ANNOTATION = re.compile(r'kiln-game-value:\s*(.*?)\s*(?:\*/)?\s*$')
ANNOTATION_FORMS = ('sigdb ', 'kiln.types ', 'record ', 'not a game value:', 'kept:')
ALLOW_REASONS = ('pending ', 'not a game value:', 'kept:')

HEX = r'0[xX][0-9a-fA-F]+'
NUM = r'(?:0[xX][0-9a-fA-F]+|\d+)(?![.\w\'])'
NONZERO = r'(?!0(?:[xX]0*)?(?![0-9a-fA-F.\w\']))'  # before NUM: not 0 (an offset or cell compared with 0 is a presence test)
BIT = r'(?:1u?l{0,2}\s*<<\s*\d+)'
# a constant's value: a number (a negative hex one too: a frame slot, `kBlock = -0x60`), a bit, or bits ORed together
# (`(1u << 0) | (1u << 8)`: the whole expression is the literal, so a moved bit is a new literal)
BITS = r'\(?\s*' + BIT + r'\s*\)?(?:\s*\|\s*\(?\s*' + BIT + r'\s*\)?)*'
CONST_VALUE = r'(' + BITS + r'|-\s*0[xX][0-9a-fA-F]+(?![.\w\'])|' + NUM + r')'
# names of constants: a layout constant by its name; Kiln's own limits by theirs
LAYOUT_NAME = re.compile(r'(?i:offset|off$|off_|stride|size|bytes|block|pitch)|^k?_?Off(?=[A-Z0-9_])')
DECIMAL_LAYOUT_NAME = re.compile(r'(?i:offset|off$|off_|stride)|^k?_?Off(?=[A-Z0-9_])')
FLAG_NAME = re.compile(r'(flag|mask|bit)', re.I)
KILN_LIMIT_NAME = re.compile(r'^k?_?(max|min|cap|limit|version|magic)|(max|limit|version|magic)', re.I)
HASH_LIKE = re.compile(r'0[xX][0-9a-fA-F]{8,}$')  # a 32/64-bit name hash, sentinel or address: not an offset or enum
TYPE_BUF = r'(?:u?int(?:8|16|32|64)_t|std::uint8_t|std::byte|unsigned char|char|byte|float|uint64_t)'
RX = [
    # build: exe hashes, link stamps (10-digit Unix times of 2020..2030), game build ids (8 digits from 2.4e7)
    ('build', re.compile(r'"([0-9a-fA-F]{64})"')),
    ('build', re.compile(r'(?<![\w.])(1[6-9]\d{8})(?![\w.])')),
    ('build', re.compile(r'(?<![\w.])(2[4-9]\d{6})(?![\w.])')),
    # bytes: four byte literals in a row
    ('bytes', re.compile(r'((?:\\x[0-9a-fA-F]{2}){4,})')),
    ('bytes', re.compile(r'((?:0[xX][0-9a-fA-F]{1,2}\s*,\s*){3}0[xX][0-9a-fA-F]{1,2})(?![0-9a-fA-F])')),
    # layout: game-struct size checks and buffers sized for a game struct
    ('layout', re.compile(r'static_assert\s*\(\s*((?:sizeof|offsetof|alignof)\s*\(\s*(?!(?:struct\s+)?Kiln)[^()]*(?:\([^()]*\))?[^()]*\)\s*==\s*'
                          + NUM + r')')),
    ('layout', re.compile(r'\b' + TYPE_BUF + r'\s+\w+\s*(\[\s*' + HEX + r'\s*\])')),
    # offset: displacements
    ('offset', re.compile(r'(?:(?<=[\w)\]])|(?<=[\w)\]]\s))\s*([-+*]\s*' + HEX + r')(?![\w.])')),
    ('offset', re.compile(r'(?<=[\w)\]])\s*(\[\s*' + HEX + r'\s*\])')),
    ('offset', re.compile(r'\.((?:add|offset|byte_add|byte_offset|sub)\(\s*' + NUM + r'\s*\))')),
    ('offset', re.compile(r'\b(?:rd\w*|wr\w*|read_\w+|write_\w+|read|write|rdv|seh_read\w*|seh_copy|guarded_read\w*|peek\w*|poke\w*|'
                          r'u8|u16|u32|u64|i32|f32|U8|U16|U32|U64|I8|I16|I32|I64|F32|F64|Ptr|String|Array|ReadUnaligned|'
                          r'Read(?:U?Int\d+|Byte|Single|Double|IntPtr|Ptr)?|Write(?:U?Int\d+|Byte|Single|Double|IntPtr)?)\s*(?:<[^<>()]*>)?\(\s*'
                          r'[A-Za-z_][\w.]*(?:->\w+)*\s*([-+]\s*\d+)\s*[,)]')),
    ('offset', re.compile(r'(?:reinterpret_cast<[^<>;]*>|\(\s*(?:const\s+)?[\w:]+\s*\*+\s*\))\s*\(\s*[A-Za-z_][\w.]*(?:->\w+)*\s*'
                          r'([-+]\s*\d+)\s*\)')),
    ('offset', re.compile(r'\bMarshal\.(?:Read|Write)\w+\(\s*[\w.]+\s*,\s*(' + NUM + r')')),
    ('offset', re.compile(r'\b(\w*(?:[oO]ffset|_off|_at|[cC]ell)\s*[!=]=\s*' + NONZERO + NUM + r')')),
    # bytes: an IDA-style pattern string ("48 8B ?? 05", four tokens or more) outside sigdb
    ('bytes', re.compile(r'"((?:(?:[0-9A-Fa-f]{2}|\?\??)\s+){3,}(?:[0-9A-Fa-f]{2}|\?\??))\s*"')),
]
# offset: a typed accessor given the displacement as its second argument, `rd<uint32_t>(info, 0x674)`,
# `field<uintptr_t>(h, 0x20)`, `wr<float>(p, 0x2c, v)`; the literal keeps the accessor and its type: `rd<uint32_t>(,0x674)`.
# Offset 0 says nothing; `std::get`, `x.get` and `p->at` are not accessors (the lookbehind).
ACCESSOR = re.compile(r'(?<![\w.:>])((?:rd|rdv|wr|wrv|at|get|set|field|read|write|peek|poke|load|store)\s*<[^<>()]*>)\s*\(\s*'
                      r'[^,()]+?\s*,\s*((?:0[xX]0*[1-9a-fA-F][0-9a-fA-F]*|[1-9]\d*)(?![.\w\']))\s*[,)]')
# a comment calling the numbers below the game's reflection (`// enemy01::State (sigdb/types)`) names a game enum too
TYPES_DUMP = re.compile(r'sigdb/types')
# named constants (C/C++ constexpr/const, Rust const, C# const): kind by name, hex any name
CONST = re.compile(r'\b(?:constexpr|const)\s+(?:static\s+)?(?:inline\s+)?(?:constexpr\s+)?(?:[\w:]+(?:<[^<>]*>)?\s+)?'
                   r'(k[A-Z]\w*|[A-Z][A-Z0-9_]{2,}|[A-Z]\w*)\s*(?::\s*\w+\s*)?=\s*(?:static_cast<[^<>]*>\()?\s*' + CONST_VALUE)
MORE_CONST = re.compile(r',\s*(k[A-Z]\w*|[A-Z]\w*)\s*=\s*' + CONST_VALUE)
GAME_TYPE = re.compile(r'\b(?:keen|ecs)::[A-Z]\w*')
CAMEL = re.compile(r'\b[A-Z][a-z0-9]+[A-Z][A-Za-z0-9]*\b')
# the game's own type names, from the committed reflection dumps (sigdb/types/<side>/*.json): a line that names one of the
# game's enums is about its numbers; one that names a struct, about its layout. load_game_types() fills them.
GAME_ENUMS, GAME_STRUCTS = set(), set()


def load_game_types(root):
    GAME_ENUMS.clear()
    GAME_STRUCTS.clear()
    for side in ('server', 'client'):
        d = os.path.join(root, 'sigdb/types', side)
        for f in sorted(os.listdir(d)) if os.path.isdir(d) else ():
            try:
                with open(os.path.join(d, f), encoding='utf-8') as fh:
                    types = json.load(fh).get('types', [])
            except (OSError, ValueError, AttributeError):
                continue
            for t in types if isinstance(types, list) else ():
                n = t.get('name', '') if isinstance(t, dict) else ''
                if CAMEL.fullmatch(n or ''):  # two capitals at least: "Health" or "Time" alone say nothing
                    (GAME_ENUMS if 'values' in t else GAME_STRUCTS).add(n)


def names_game(text, which):
    return any(w in which for w in CAMEL.findall(text))


# a number compared with, or given to an enumerator of, a game type the line names: an enum number
ENUM_NEAR = re.compile(r'(?:==|!=|\bcase)\s*(\d+)(?![.\w\'])')
ENUM_ARG = re.compile(r'[(,]\s*(' + NUM + r')\s*(?=[,)])')
ENUM_DEF = re.compile(r'\b\w+\s*=\s*(\d+)(?![.\w\'])')


FUSSY = re.compile(r'[/"\']')


def split(line, state):
    """(code, comment, state): the code part of a line (strings kept) and its comment text. state: in a block comment."""
    if not state and not FUSSY.search(line):
        return line, '', False
    code, comment, i, n = [], [], 0, len(line)
    quote = None
    while i < n:
        c = line[i]
        if state:
            j = line.find('*/', i)
            if j < 0:
                comment.append(line[i:])
                return ''.join(code), ''.join(comment), True
            comment.append(line[i:j])
            i, state = j + 2, False
            continue
        if quote:
            code.append(c)
            if c == '\\' and i + 1 < n:
                code.append(line[i + 1])
                i += 2
                continue
            if c == quote:
                quote = None
            i += 1
            continue
        if c == '"' or (c == "'" and i + 2 < n and (line[i + 2] == "'" or line[i + 1] == '\\')):
            quote = c
            code.append(c)
            i += 1
            continue
        if line.startswith('//', i):
            comment.append(line[i + 2:])
            break
        if line.startswith('/*', i):
            state = True
            i += 2
            continue
        code.append(c)
        i += 1
    return ''.join(code), ''.join(comment), state


def norm(s):
    s = re.sub(r'\s+', '', s)
    return re.sub(r'0[xX]([0-9a-fA-F]+)', lambda m: '0x' + m.group(1).lower(), s)


NEEDS = {  # a cheap test before each pattern (the scan runs on every line of the scope)
    'hex': re.compile(r'0[xX][0-9a-fA-F]'),
    'long': re.compile(r'\d{8}'),
    'cmp': re.compile(r'[!=]='),
}
RX_NEEDS = [None, 'long', 'long', None, 'hex', None, 'hex', 'hex', 'hex', None, None, None, None, 'cmp', None]
RX_IN_STRINGS = [True, False, False, True] + [False] * 10 + [True]  # a hash or a byte pattern is a string; the rest is code
DIGIT = re.compile(r'\d')
STRING = re.compile(r'"(?:[^"\\]|\\.)*"|\'(?:[^\'\\]|\\.)\'')


def hits_in(code, comment, above='', cont=None):
    """[(kind, literal)] of one line's code. comment: the line's own comment; above: the comment lines right above it.
    cont: the line continues a statement opened above, ('enum' | 'const', the opening line's code, comment and the comment
    above it): an enum body or a constant list over several lines is judged by its opening line."""
    out, taken = [], []
    if not DIGIT.search(code):
        return out
    have = {k: bool(rx.search(code)) for k, rx in NEEDS.items()}

    def add(kind, m, g=1, literal=None):
        a, b = m.span(g)
        if any(a < y and x < b for x, y in taken):
            return
        taken.append((a, b))
        out.append((kind, literal or norm(m.group(g))))

    bare = STRING.sub(lambda m: m.group(0)[0] + ' ' * (len(m.group(0)) - 2) + m.group(0)[-1], code)  # same offsets
    opened = cont[1] if cont else ''
    line = code + ' ' + comment
    game = bool(GAME_TYPE.search(line + ' ' + opened)) or names_game(line + ' ' + opened, GAME_STRUCTS) or \
        names_game(line + ' ' + opened, GAME_ENUMS)
    enum_here = names_game(line, GAME_ENUMS)
    enum_decl = enum_here or names_game(above + ' ' + opened, GAME_ENUMS) or bool(TYPES_DUMP.search(above + ' ' + opened))

    def constant(name, value, span):
        is_hex = value.lstrip('- \t').lower().startswith('0x')
        taken.append(span)
        if KILN_LIMIT_NAME.search(name) or HASH_LIKE.match(value.lstrip('- \t')):
            return
        if '<<' in value:
            if not enum_decl:
                return
            kind = 'enum'
        elif is_hex:
            kind = 'enum' if enum_decl or (FLAG_NAME.search(name) and game) else 'layout'
        elif DECIMAL_LAYOUT_NAME.search(name) or (game and LAYOUT_NAME.search(name)):
            kind = 'layout'
        elif (enum_decl or (game and GAME_TYPE.search(line))) and int(value) >= 2:
            kind = 'enum'
        else:
            return
        out.append((kind, '%s=%s' % (name, norm(value))))

    for m in CONST.finditer(bare):
        constant(m.group(1), m.group(2), m.span(2))
        end = bare.find(';', m.end())
        for n in MORE_CONST.finditer(bare, m.end(), end if end >= 0 else len(bare)):
            constant(n.group(1), n.group(2), n.span(2))
    if cont and cont[0] == 'const' and (game or enum_decl):  # `constexpr uint32_t kA = 0x10,\n    kB = 0x18;` on game types
        end = bare.find(';')
        for n in MORE_CONST.finditer(', ' + bare, 0, (end + 2) if end >= 0 else len(bare) + 2):
            a, b = n.span(2)
            constant(n.group(1), n.group(2), (a - 2, b - 2))
    for (kind, rx), need, strings in zip(RX, RX_NEEDS, RX_IN_STRINGS):
        if need and not have[need]:
            continue
        for m in rx.finditer(code if strings else bare):
            if kind in ('offset', 'layout') and HASH_LIKE.search(re.sub(r'[\]\s)]+$', '', m.group(1))):
                continue
            add(kind, m)
    for m in ACCESSOR.finditer(bare):
        if not HASH_LIKE.match(m.group(2)):
            add('offset', m, 2, '%s(,%s)' % (norm(m.group(1)), norm(m.group(2))))
    enum_body = bool(cont and cont[0] == 'enum' and (enum_decl or GAME_TYPE.search(opened)))
    if enum_here or GAME_TYPE.search(line) or enum_body:
        for m in ENUM_NEAR.finditer(bare):
            if int(m.group(1)) >= 2:
                add('enum', m)
        if re.search(r'\benum\b', code) or enum_body:
            for m in ENUM_DEF.finditer(bare):
                add('enum', m)
    if names_game(comment, GAME_ENUMS):  # a bare number where the comment names a game enum: f(x, 0x38 /* PlayerInputType: none */)
        for m in ENUM_ARG.finditer(bare):
            if int(m.group(1), 0) >= 2:
                add('enum', m)
    return out


def sources(root, only=None):
    files = subprocess.run(['git', '-C', root, 'ls-files', 'native', 'managed'], capture_output=True, text=True,
                           check=True).stdout.split()
    out = []
    for f in files:
        if only and not any(f == p or f.startswith(p.rstrip('/') + '/') for p in only):
            continue
        if EXCLUDE.search(f):
            continue
        if any(f.startswith(p) and f.endswith(ext) for p, ext in SCOPE):
            out.append(f)
    return out


MAX_COVER = 64
BLOCK_HEAD = re.compile(r'(?:\)|\belse|\bdo|\btry|=>)\s*\{$')   # `if (..) {`, `else {`: a block opens, not an initializer
GOES_ON = re.compile(r'[=+\-*/%|&^?:<]$')                            # an expression that goes on to the next line
OPEN = re.compile(r'[(\[{]')
CLOSE = re.compile(r'[)\]}]')


def statement_ends(code, depth, list_decl):
    """After a line an annotation covers: does its statement end there? depth: brackets the statement still has open;
    list_decl: it began as a constant declaration (`constexpr uint32_t kA = 0x10,` goes on to `kB = 0x18;`). A byte
    array or a call ends at its closing bracket and `;`, an enum at its closing brace, a table row at its `,`, and a block
    statement with its head (`if (offset != 0x28) {` covers that line, not the block)."""
    c = code.rstrip()
    if depth > 0:
        return bool(BLOCK_HEAD.search(c)) and not re.search(r'\benum\b', c)
    if re.search(r'\benum\b', c) and not re.search(r'[{};]', c):  # C#: `public enum X : byte`, its brace below
        return False
    if GOES_ON.search(c):
        return False
    return not (list_decl and c.endswith(','))
MAX_ABOVE = 2000  # characters of the comment block above a line kept as its context (a long block names its type first)


def scan(root, path):
    """(hits [(line, kind, literal, text)], annotation problems [(line, text)])."""
    try:
        with open(os.path.join(root, path), encoding='utf-8', errors='replace') as fh:
            lines = fh.read().split('\n')
    except OSError:
        return [], []
    rust = path.endswith('.rs')
    hits, bad = [], []
    state = False
    covered = False   # an annotation covers one statement (statement_ends; MAX_COVER lines at most)
    span = depth = 0  # lines covered so far; brackets the covered statement has open
    list_decl = False # the covered statement is a constant declaration (a list of them may go on after a `,`)
    above = ''        # the comment lines right above the current line
    heading = ''      # the comments above the earlier lines of a run of constant declarations (no blank line between)
    pending = False   # a comment-only annotation line: covers the next statement
    cont, cont_span = None, 0  # an enum body or a constant list still open: ('enum' | 'const', its opening line)
    enum_head = ''             # the line before was `enum X : byte` with its brace still to come (C#)
    for i, line in enumerate(lines, 1):
        if rust and re.match(r'\s*#\[cfg\(test\)\]', line):
            break
        code, comment, state = split(line, state)
        if not code.strip():
            if comment:
                above = (above + ' ' + comment)[-MAX_ABOVE:]
            else:
                above = heading = ''
        m = ANNOTATION.search(comment)
        if m:
            text = m.group(1)
            if not text.startswith(ANNOTATION_FORMS):
                bad.append((i, text))
            elif code.strip():
                covered, span, depth, list_decl = True, 0, 0, bool(CONST.search(code))
            else:
                pending = True
                continue
        if not code.strip():
            continue
        if pending:
            covered, pending, span, depth, list_decl = True, False, 0, 0, bool(CONST.search(code))
        # a heading comment over a block of constants names the game type for the whole block:
        #   // keen::actor::StateFlag and PlayerInputType bits
        #   constexpr uint8_t kGrounded = 0, kDead = 7, ...,
        #                     kUnderWater = 44;
        #   constexpr int kJump = 32, kSprint = 53, kSneak = 55;   <- judged with the heading (flight.cpp before 419d6459)
        decl = bool(cont) or bool(CONST.search(code))
        context = (heading + ' ' + above).strip() if decl else above
        if not covered:
            for kind, lit in hits_in(code, comment, context, cont):
                hits.append((i, kind, lit, line.strip()))
        heading = context[-MAX_ABOVE:] if decl else ''
        if cont:
            cont_span += 1
            if ('}' in code if cont[0] == 'enum' else ';' in code) or cont_span > MAX_COVER:
                cont, cont_span = None, 0
        else:
            c = code.rstrip()
            if enum_head and c.lstrip().startswith('{') and c.count('{') > c.count('}'):  # C#: the brace on its own line
                cont, cont_span = ('enum', enum_head), 0
            elif re.search(r'\benum\b', code) and c.count('{') > c.count('}'):
                cont, cont_span = ('enum', code + ' ' + comment + ' ' + above), 0
            elif c.endswith(',') and '{' not in c and CONST.search(c):
                cont, cont_span = ('const', code + ' ' + comment + ' ' + above), 0
        enum_head = (code + ' ' + comment + ' ' + above) if (re.search(r'\benum\b', code) and not re.search(r'[{};]', code)) else ''
        above = ''
        if covered:
            span += 1
            bare = STRING.sub('""', code)
            depth += len(OPEN.findall(bare)) - len(CLOSE.findall(bare))
            if span > MAX_COVER or statement_ends(code, depth, list_decl):
                covered = False
    return hits, bad


def allowlist(root):
    rows, bad = {}, []
    p = os.path.join(root, 'tools/gate/game_values.tsv')
    try:
        with open(p, encoding='utf-8') as fh:
            text = fh.read().split('\n')
    except OSError:
        return rows, bad
    for n, line in enumerate(text, 1):
        if line.startswith('#') or not line.strip():
            continue
        c = line.rstrip('\n').split('\t')
        if len(c) < 5:
            bad.append('game_values.tsv:%d: a row needs path, kind, literal, count and reason' % n)
            continue
        path, kind, lit, count, reason = c[0], c[1], c[2], c[3], '\t'.join(c[4:]).strip()
        if not reason.startswith(ALLOW_REASONS):
            bad.append('game_values.tsv:%d: the reason must start with %s' % (n, ' / '.join('"%s"' % r.strip() for r in ALLOW_REASONS)))
            continue
        if kind == '*':
            if lit != '*' or count != '*' or reason.startswith('pending'):
                bad.append('game_values.tsv:%d: a whole-file row is "<path>\t*\t*\t*\tnot a game value: <why>" (or kept: <why>)' % n)
                continue
            rows[(path, '*', '*')] = {'count': None, 'reason': reason, 'line': n}
            continue
        if kind not in KINDS or not count.isdigit() or int(count) < 1:
            bad.append('game_values.tsv:%d: kind is one of %s and count a number from 1' % (n, ', '.join(KINDS)))
            continue
        if (path, kind, lit) in rows:
            bad.append('game_values.tsv:%d: a second row for %s %s %s' % (n, path, kind, lit))
            continue
        rows[(path, kind, lit)] = {'count': int(count), 'reason': reason, 'line': n}
    return rows, bad


def reason_class(reason):
    return 'pending' if reason.startswith('pending') else 'kept' if reason.startswith('kept') else 'not a game value'


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--root', default=os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
    ap.add_argument('--warn', action='store_true', help='print the findings but exit 0 (emergency hotfix)')
    ap.add_argument('--list', action='store_true', help='list every hit and its standing')
    ap.add_argument('--json', help='write every hit and its standing as JSON here (the inventory\'s source)')
    ap.add_argument('paths', nargs='*', help='only these files or folders (repo-relative)')
    a = ap.parse_args(argv)
    if a.warn is False and os.environ.get('KILN_GAME_VALUES_WARN') == '1':
        a.warn = True
    try:
        load_game_types(a.root)
        files = sources(a.root, a.paths)
        allow, findings = allowlist(a.root)
    except (OSError, subprocess.CalledProcessError) as e:
        print('game-values: could not run: %s' % e)
        return 2
    counts = collections.Counter()
    stale, records = [], []
    used = collections.Counter()
    for f in files:
        hits, bad = scan(a.root, f)
        for line, text in bad:
            findings.append('%s:%d: "kiln-game-value: %s": say the source or the reason (%s)' % (
                f, line, text, ', '.join(x.strip() for x in ANNOTATION_FORMS)))
        whole = allow.get((f, '*', '*'))
        seen = collections.Counter()
        at = collections.defaultdict(list)  # (kind, literal): its lines in this file
        for line, kind, lit, _ in hits:
            at[(kind, lit)].append(str(line))
        for line, kind, lit, text in hits:
            seen[(kind, lit)] += 1
            row = allow.get((f, kind, lit))
            if whole:
                standing = reason_class(whole['reason'])
                counts[standing] += 1
            elif row and seen[(kind, lit)] <= row['count']:
                standing = reason_class(row['reason'])
                used[(f, kind, lit)] += 1
                counts[standing] += 1
            else:
                standing = 'NEW'
                counts['NEW'] += 1
                more = ''
                if row:  # one use more than the row allows: the new one may be any of them, not only the last
                    more = ' (the allowlist has %d use(s) of it, the file %d: lines %s)' % (
                        row['count'], len(at[(kind, lit)]), ', '.join(at[(kind, lit)]))
                findings.append('%s:%d: %s %s outside sigdb and kiln.types%s: source it per build (docs/kiln/sigport.md, '
                                '"Game values come from the build"), or say why with "// kiln-game-value: <source or reason>"'
                                % (f, line, kind, lit, more))
            records.append({'path': f, 'line': line, 'kind': kind, 'literal': lit, 'standing': standing, 'text': text[:240]})
            if whole:
                used[(f, '*', '*')] += 1
    scanned = set(files)
    for key, row in sorted(allow.items()):
        f = key[0]
        if a.paths and f not in scanned:
            continue
        if not os.path.exists(os.path.join(a.root, f)):
            stale.append('%s (gone)' % f)
        elif key[1] == '*':
            if not used[key]:
                stale.append('%s (whole file: no hit found now)' % f)
        elif used[key] < row['count']:
            stale.append('%s %s %s (%d of %d found now)' % (f, key[1], key[2], used[key], row['count']))
    if a.list:
        for r in records:
            print('  %-70s %-7s %-34s %s' % ('%s:%d' % (r['path'], r['line']), r['kind'], r['literal'][:34], r['standing']))
    for s in stale:
        print('game-values: stale allowlist row: ' + s)
    for x in findings:
        print('game-values: %s %s' % ('WARN' if a.warn else 'FAIL', x))
    if a.json:
        with open(a.json, 'w', encoding='utf-8') as fh:
            json.dump({'files': len(files), 'counts': counts, 'stale': stale, 'findings': findings, 'hits': records}, fh,
                      indent=1, sort_keys=True)
    by = collections.Counter(r['kind'] for r in records)
    summary = '%d files scanned, %d game-value literals (%s): %d pending, %d kept, %d not game values, %d new' % (
        len(files), len(records), ', '.join('%s %d' % (k, by[k]) for k in KINDS if by[k]),
        counts['pending'], counts['kept'], counts['not a game value'], counts['NEW'])
    if stale:  # a row above its count would let a new use of its literal in unseen: lower or delete it
        summary += '; %d stale allowlist row(s) to lower or delete' % len(stale)
    if findings and not a.warn:
        print('game-values: FAILED: %d finding(s); %s' % (len(findings), summary))
        return 1
    if findings:
        print('game-values: WARN: %d finding(s), not blocking (warn mode); %s' % (len(findings), summary))
        return 0
    print('game-values: OK: %s' % summary)
    return 0


if __name__ == '__main__':
    sys.exit(main())
