#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Link and run items-stock-ui-test's actual CMake source list (the ingredient rows' available count, stations.stock_ui:
# its call sites and, since 0.2.0-dev.32.14, the inlined option count's mid hook) on a Linux runner, without Wine or a
# game, with the respec fixture's host header (C++ exceptions model the guards; the Windows-only fault checks are left out).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/items-host-tests
mkdir -p "$out"
mapfile -t sources < <(python3 -I - "$here/../CMakeLists.txt" <<'PY'
from pathlib import Path
import re
import sys
path = Path(sys.argv[1])
match = re.search(r'add_executable\(items-stock-ui-test\s+([^)]*)\)', path.read_text())
if match is None:
    raise SystemExit('items-stock-ui-test target missing')
for source in match.group(1).split():
    print(path.parent / source)
PY
)
((${#sources[@]}))
g++ -std=c++20 -O1 -g -pthread -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Wno-missing-field-initializers \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined -include "$here/respec_sources_host.h" \
    -I"$here/../../content/tests/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    -ffunction-sections -fdata-sections "${sources[@]}" -Wl,--gc-sections -o "$out/stock_ui_runtime_test"
ASAN_OPTIONS=detect_leaks=0 "$out/stock_ui_runtime_test"
