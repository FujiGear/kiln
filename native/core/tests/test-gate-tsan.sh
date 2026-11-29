#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# ThreadSanitizer suite of the Gate's queue and turn (src/services/gate_core.cpp): tests/gate_queue_tsan_test.cpp. Any race
# report fails it (halt_on_error). Build output: $KILN_OUT/core-tests.
#   native/core/tests/test-gate-tsan.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=thread \
    -I"$here/../abi" -I"$here/../src" -I"$here/../../third_party" -o "$out/gate_queue_tsan_test" "$here/gate_queue_tsan_test.cpp" "$here/../src/services/gate_core.cpp"
TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1 ${TSAN_OPTIONS:-}" "$out/gate_queue_tsan_test"
