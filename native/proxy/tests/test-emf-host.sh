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
a = s.index('template <size_t N>\nbool marker(')
b = s.index('// A whole file as read-only bytes', a)
c = s.index('uint32_t classify(')
d = s.index('// ---- chain loading', c)
Path(sys.argv[2]).write_text(s[a:b] + s[c:d])
PY
"${CXX:-clang++}" -std=c++20 -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" \
    "$here/emf_host_test.cpp" -o "$out/emf_host_test"
"$out/emf_host_test"
