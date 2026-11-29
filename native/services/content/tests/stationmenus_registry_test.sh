#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln:stationMenus over kiln.stationmenus' layouts (stationmenus_registry.cpp, menulayout.cpp, registry/declared.cpp; lane
# G13), on the host, with ASan/UBSan.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== stationmenus-registry-test (host)"
r=$here/../registry
g++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function -D__fastcall= -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/host" -I"$here/.." -I"$here/../registry" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    "$here/stationmenus_registry_test.cpp" "$r/declared.cpp" "$r/ir.cpp" "$r/compose.cpp" -o "$out/stationmenus-registry-test"
"$out/stationmenus-registry-test" "$here/../../../../schema/registry/kiln"
