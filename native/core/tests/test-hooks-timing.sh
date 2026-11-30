#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host-only handler timing, snapshots and tick-stats JSON, with ASan/UBSan. Never runs a Windows artifact.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
"${CXX:-clang++}" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$here/../abi" -I"$here/../src" "$here/hooks_timing_test.cpp" "$here/../src/tasks_stats.cpp" \
    -o "$out/hooks_timing_test"
"$out/hooks_timing_test" "$here/../src/services/hooks_chain.cpp" "$here/../src/tick.cpp"
