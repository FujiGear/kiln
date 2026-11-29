#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# rbytes::member_typed (registry/model_bytes.cpp, dev.32 J1d: the registry views' reads of variants) over hand-made bytes and
# types, through gd::resolve (gamedata_walk.cpp), on the host, with ASan/UBSan.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== rbytes-typed-test (host)"
g++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-missing-field-initializers -D__fastcall= -ffunction-sections -fdata-sections \
    -fsanitize=address,undefined -I"$here/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    "$here/rbytes_typed_test.cpp" -Wl,--gc-sections -o "$out/rbytes-typed-test"
"$out/rbytes-typed-test"
