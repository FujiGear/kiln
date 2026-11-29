#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the Gate core's aliases (lane G8: kiln.internal.gate register_alias) against fakes, with ASan/UBSan:
# tests/gate_alias_test.cpp. Build output: $KILN_OUT/core-tests.
#   native/core/tests/test-gate-alias.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../abi" -I"$here/../src" -I"$here/../../third_party" -o "$out/gate_alias_test" "$here/gate_alias_test.cpp" "$here/../src/services/gate_core.cpp"
"$out/gate_alias_test"
