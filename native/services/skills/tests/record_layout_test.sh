#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Production writer, with SEH spelled as host C++ exceptions. Fixture memory only; no game or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/skills-record-layout
mkdir -p "$out"
python3 - "$here/../shadow.cpp" "$out/record_writer_under_test.h" <<'PY'
from pathlib import Path
import sys
source = Path(sys.argv[1]).read_text()
start = source.index('bool write_records(')
end = source.index('\nstd::atomic<bool> g_ui_fault', start)
Path(sys.argv[2]).write_text(source[start:end].replace('__try', 'try').replace('__except (EXCEPTION_EXECUTE_HANDLER)', 'catch (...)'))
PY
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/.." -I"$here/../../../core/abi" -I"$out" "$here/record_layout_test.cpp" -o "$out/test"
"$out/test"
