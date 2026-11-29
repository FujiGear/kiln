#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.content (dev.32 G6b): newcontent.cpp makes the drops registry's appended stacks in a table's root group, and the walk lists
# them after the game's stacks (drop_appends_test.cpp: the real newcontent.cpp and drop_walk.h over a made-up table), on the host.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== drop-appends-test (host)"
g++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Wno-unused-variable \
    -Wno-unused-but-set-variable -Wno-type-limits -D__fastcall= -ffunction-sections \
    -fdata-sections -fsanitize=address,undefined -fno-sanitize-recover=undefined -I"$here/host" -I"$here/.." \
    -I"$here/../../../core/abi" -I"$here/../../../third_party" "$here/drop_appends_test.cpp" -Wl,--gc-sections \
    -o "$out/drop-appends-test"
ASAN_OPTIONS=detect_leaks=0 "$out/drop-appends-test"
