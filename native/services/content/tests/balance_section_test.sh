#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The resident balance section, including real gamedata discovery, status and world reset, with host fakes.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
# Leave unused API-table functions to section GC instead of retaining them as ASan global roots;
# heap and stack address checks and UBSan remain enabled for the discovery/lifecycle code exercised here.
g++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function -D__fastcall= -ffunction-sections -fdata-sections \
    -fsanitize=address,undefined --param=asan-globals=0 -I"$here/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    "$here/balance_section_test.cpp" "$here/../gamedata_res.cpp" -Wl,--gc-sections -o "$out/balance-section-test"
"$out/balance-section-test"
