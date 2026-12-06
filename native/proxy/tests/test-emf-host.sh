#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Execute the proxy's on-disk EMF classification on the host; no Windows DLL is loaded.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/emf-nochain-test
mkdir -p "$out"
python3 -I - "$here/../dinput8.cpp" "$out/classify.inc" <<'PY'
from pathlib import Path
import sys
s = Path(sys.argv[1]).read_text()
notice = "EMF's own loader is not needed: Kiln runs EMF mods itself"
native = Path(sys.argv[1]).resolve().parent.parent
assert notice not in s, "proxy repeats kiln-emf's player notice"
assert notice not in (native / 'core/src/boot.cpp').read_text(), "boot repeats kiln-emf's player notice"
assert (native / 'plugins/emf/src/plugin.cpp').read_text().count(notice) == 1, "kiln-emf owns the player notice"
print('EMF loader notice: only kiln-emf owns the player-facing text')
a = s.index('template <size_t N>\nbool marker(')
b = s.index('// A whole file as read-only bytes', a)
c = s.index('uint32_t classify(')
d = s.index('// ---- chain loading', c)
# Use the real export-name checks with a synthetic PE export directory.
checks = s[s.index('        if (!strcmp(name, "KilnProxyInfo")'):s.index('    }\n    return true;', s.index('        if (!strcmp(name, "KilnProxyInfo")'))]
Path(sys.argv[2]).write_text('static bool export_flags(const unsigned char*, size_t, unsigned* flags) {\n*flags = exports; const char* name = symbol;\n' + checks + 'return true; }\n' + s[a:b] + s[c:d])
PY
"${CXX:-clang++}" -std=c++20 -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" \
    "$here/emf_host_test.cpp" -o "$out/emf_host_test"
"$out/emf_host_test"
