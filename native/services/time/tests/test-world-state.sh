#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the Gate's worldState kind (lane G9: native/services/time/world_state.cpp, the hub of kiln.internal.worldstate)
# over the real Gate core and actions store, with ASan/UBSan: tests/world_state_test.cpp. Build output: $KILN_OUT/time-tests.
#   native/services/time/tests/test-world-state.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$here/../../..
out=${KILN_OUT:-$native/build}/time-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$native/core/abi" -I"$native/core/src" -I"$native/third_party" -o "$out/world_state_test" "$here/world_state_test.cpp" \
    "$here/../world_state.cpp" "$native/core/src/services/gate_core.cpp" "$native/core/src/services/gate_actions_store.cpp"
"$out/world_state_test"
