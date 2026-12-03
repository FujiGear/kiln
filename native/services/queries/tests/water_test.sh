#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.queries water's logic (water_core.h) on the host, with ASan/UBSan: the request's checks, the level search over a
# fake surface, a fault mid-search, the per-step budget. No game.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-/tmp/kiln-queries-tests}/queries-water-test
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" -o "$out/water_test" "$here/water_test.cpp"
"$out/water_test"
