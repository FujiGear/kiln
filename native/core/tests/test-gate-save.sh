#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the Gate's saved records (src/services/gate_save.cpp, G1b), with ASan/UBSan:
#   native/core/tests/test-gate-save.sh
# Build output: $KILN_OUT/core-tests (KILN_OUT default native/build).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/stubs" -I"$here/../abi" -I"$here/../src" -I"$here/../../third_party" \
    -o "$out/gate_save_test" "$here/gate_save_test.cpp"
"$out/gate_save_test"
