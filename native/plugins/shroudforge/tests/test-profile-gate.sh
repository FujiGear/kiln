#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of kiln-shroudforge's game build check (src/profile_gate.h): an exe with no ShroudForge profile means no
# ShroudForge runtime this start, with the reason recorded. ASan/UBSan:
#   native/plugins/shroudforge/tests/test-profile-gate.sh
# Build output: $KILN_OUT/sf-tests (KILN_OUT default native/build).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../../build}/sf-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -I"$here/../src" -I"$here/../../../third_party" -o "$out/sf_profile_gate_test" "$here/profile_gate_test.cpp"
"$out/sf_profile_gate_test"
