#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Link and run items-respec-sources-test's actual CMake source list on a Linux runner, without Wine or a game. A missing
# production dependency (notably ReceivedTag) must fail the link, not be hidden by a test-only definition.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/items-host-tests
mkdir -p "$out"
mapfile -t sources < <(python3 -I - "$here/../CMakeLists.txt" <<'PY'
from pathlib import Path
import re
import sys
path = Path(sys.argv[1])
match = re.search(r'add_executable\(items-respec-sources-test\s+([^)]*)\)', path.read_text())
if match is None:
    raise SystemExit('items-respec-sources-test target missing')
for source in match.group(1).split():
    print(path.parent / source)
PY
)
((${#sources[@]}))
g++ -std=c++20 -O1 -g -pthread -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Wno-missing-field-initializers \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined -include "$here/respec_sources_host.h" \
    -I"$here/../../content/tests/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    -ffunction-sections -fdata-sections "${sources[@]}" -Wl,--gc-sections -o "$out/respec_sources_runtime_test"
"$out/respec_sources_runtime_test"
