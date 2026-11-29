#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The collider merge of villager combat bodies (gamedata_bootstruct.cpp boot_merge_colliders) on hand-made templates, on the host.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-missing-field-initializers -D__fastcall= -ffunction-sections -fdata-sections \
    -fsanitize=address,undefined -I"$here/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    "$here/mergecolliders_test.cpp" -Wl,--gc-sections -o "$out/mergecolliders-test"
"$out/mergecolliders-test"
