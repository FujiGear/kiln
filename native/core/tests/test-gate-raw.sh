#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the Gate's raw tier (src/services/gate_core.cpp, DESIGN 5.1) against a fake Native-tier back-end, with
# ASan/UBSan: tests/gate_raw_test.cpp. Build output: $KILN_OUT/core-tests.
#   native/core/tests/test-gate-raw.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../abi" -I"$here/../src" -I"$here/../../third_party" -o "$out/gate_raw_test" "$here/gate_raw_test.cpp" "$here/../src/services/gate_core.cpp"
"$out/gate_raw_test"
