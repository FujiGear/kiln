#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host tests of kiln.playerstate's pure parts (the client action leases, the hold point and its holders), with ASan/UBSan:
#   KILN_OUT=<build dir> native/services/players/tests/run.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/players-host-test
mkdir -p "$out"
flags=(-std=c++20 -O1 -g -pthread -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined)
g++ "${flags[@]}" "$here/client_leases_test.cpp" -o "$out/client_leases_test"
"$out/client_leases_test"
g++ "${flags[@]}" "$here/held_inputs_test.cpp" -o "$out/held_inputs_test"
"$out/held_inputs_test"
g++ "${flags[@]}" "$here/progression_caches_test.cpp" -o "$out/progression_caches_test"
"$out/progression_caches_test"
g++ "${flags[@]}" "$here/progression_refresh_test.cpp" -o "$out/progression_refresh_test"
"$out/progression_refresh_test"
# Compile the production glue with host fakes; this models fault control flow, not Windows SEH.
g++ "${flags[@]}" -Wno-unused-function -Wno-unused-parameter -Wno-missing-field-initializers \
    '-D__except(x)=catch(...)' -I"$here/../../content/tests/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    "$here/progression_refresh_runtime_test.cpp" -Wl,--gc-sections -ffunction-sections -fdata-sections \
    -o "$out/progression_refresh_runtime_test"
"$out/progression_refresh_runtime_test"
