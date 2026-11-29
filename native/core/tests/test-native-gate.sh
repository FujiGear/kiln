#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of native_gate.h (a native mod's Gate generation from native.json "gate"), ASan/UBSan.
#   native/core/tests/test-native-gate.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../src" -I"$here/../../third_party" -o "$out/native_gate_test" "$here/native_gate_test.cpp"
"$out/native_gate_test"
