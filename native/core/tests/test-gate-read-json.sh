#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of Gate::read_json for text fields (ENUM and ID through the binder's read_json, else read()): gate_read_json_test.cpp
# over the real core (src/services/gate_core.cpp), ASan/UBSan. Build output: $KILN_OUT/core-tests.
#   native/core/tests/test-gate-read-json.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../abi" -I"$here/../src" -I"$here/../../third_party" -o "$out/gate_read_json_test" "$here/gate_read_json_test.cpp" "$here/../src/services/gate_core.cpp"
"$out/gate_read_json_test"
