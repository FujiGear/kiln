#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise the real revision combiner without the rest of the game's registry-stage environment.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
python3 -I -B - "$here/../registry/stage_service.cpp" "$out/export_revision.inc" <<'PY'
from pathlib import Path
import sys
source = Path(sys.argv[1]).read_text()
begin = source.index("uint64_t content_export_revision() {")
end = source.index("\n}\n", begin) + 3
Path(sys.argv[2]).write_text(source[begin:end])
PY
g++ -std=c++20 -O1 -g -Wall -Wextra -D__fastcall= -DKILN_CONTENT_GAMEDATA -ffunction-sections -fdata-sections \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined -I"$here/host" -I"$here/../../../core/abi" \
    -I"$here/../../../third_party" -I"$out" "$here/export_revision_test.cpp" -Wl,--gc-sections -o "$out/export-revision-test"
"$out/export-revision-test"
