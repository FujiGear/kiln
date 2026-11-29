#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the Gate's per-frame binder (gate_frame.h, lane G10) over the real Gate core and actions store, with
# ASan/UBSan: tests/gate_frame_test.cpp. Build output: $KILN_OUT/world-host-test.
#   native/services/world/tests/test-gate-frame.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
core=$here/../../../core
out=${KILN_OUT:-$here/../../../build}/world-host-test
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$core/abi" -I"$core/src" -I"$here/../../../third_party" -o "$out/gate_frame_test" "$here/gate_frame_test.cpp" \
    "$core/src/services/gate_actions_store.cpp" "$core/src/services/gate_core.cpp"
"$out/gate_frame_test"
