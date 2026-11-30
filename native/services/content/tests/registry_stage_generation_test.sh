#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.content registry stage (the Gate, DESIGN 3.2-3.3): composition partitioned by each mod's generation (registry/compose.cpp)
# and the generation rules (registry/stage_generation.h) over the cases Kiln.Host and kiln-manage read too
# (gate_generation_cases.json), on the host, with ASan/UBSan.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== registry-stage-generation-test (host)"
g++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    "$here/registry_stage_generation_test.cpp" "$here/../registry/ir.cpp" "$here/../registry/compose.cpp" -o "$out/registry-stage-generation-test"
"$out/registry-stage-generation-test" "$here/gate_generation_cases.json"
