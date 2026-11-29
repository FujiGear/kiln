#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The Gate's per-tick cost on the host (DESIGN 9.1): tests/gate_perf_test.cpp, -O2, no sanitizers. Prints one "perf" line
# per case (median / p99 / max per step). Build output: $KILN_OUT/core-tests.
#   native/core/tests/test-gate-perf.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O2 -DNDEBUG -Wall -Wextra -Werror -pthread \
    -I"$here/../abi" -I"$here/../src" -I"$here/../../third_party" -o "$out/gate_perf_test" "$here/gate_perf_test.cpp" "$here/../src/services/gate_core.cpp"
"$out/gate_perf_test"
