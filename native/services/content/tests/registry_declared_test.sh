#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.content registry stage: mod-declared registries (registry/declared.cpp; DESIGN 6.2, lane G13): the run-time schema
# loader, composition and the report over a declared registry, the binder back-end, live changes and Kiln's own kiln: schemas
# (schema/registry/kiln), on the host, with ASan/UBSan.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== registry-declared-test (host)"
r=$here/../registry
g++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$here/../../../core/abi" -I"$here/../registry" -I"$here/../../../third_party" \
    "$here/registry_declared_test.cpp" "$r/declared.cpp" "$r/declared_table.cpp" "$r/ir.cpp" "$r/compose.cpp" "$r/report.cpp" -o "$out/registry-declared-test"
(cd "$out" && "$out/registry-declared-test" "$here/../../../../schema/registry/kiln")
