#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.content registry views: a bench of the world progress index's reads through the view service (registry/view_service.cpp)
# over a fake game the size of the server's (12,269 templates, 1,601 chunk parts), on the host, optimised (-O2, no sanitizers:
# registry_view_service_test.sh runs the service with ASan/UBSan). KILN_BENCH_ENTITIES: entities per regular chunk (300).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== registry-view-bench-test (host, -O2)"
g++ -std=c++20 -O2 -DNDEBUG -Wall -Wextra -Wno-unused-function -Wno-missing-field-initializers -pthread \
    -I"$here/../../../third_party" -I"$here/../../../core/abi" \
    "$here/registry_view_bench_test.cpp" "$here/../registry/view_service.cpp" "$here/../registry/declared.cpp" "$here/../registry/compose.cpp" "$here/../registry/views.cpp" \
    "$here/../registry/regmap.cpp" "$here/../registry/ir.cpp" -o "$out/registry-view-bench-test"
"$out/registry-view-bench-test"
