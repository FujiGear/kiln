#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# localtexts.h (dev.32 round 3 G3b: the game client's loca tables as the Gate's localTexts pages) over hand-made bytes, on the
# host, with ASan/UBSan.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== localtexts-test (host)"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I"$here/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    "$here/localtexts_test.cpp" -o "$out/localtexts-test"
"$out/localtexts-test"
