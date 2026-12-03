#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
"${CXX:-c++}" -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I"$here/host" -I"$here/../../../core/abi" "$here/altar_ui_guard_test.cpp" -o "$out/altar-ui-guard-test"
"$out/altar-ui-guard-test"
