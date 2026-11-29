#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the Native tier's region memo (src/services/region_memo.h: read_owned's classification asks the system once
# per region of game data), with ASan/UBSan: tests/region_memo_test.cpp. Build output: $KILN_OUT/core-tests.
#   native/core/tests/test-region-memo.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../src" -o "$out/region_memo_test" "$here/region_memo_test.cpp"
"$out/region_memo_test"
