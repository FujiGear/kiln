#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The resident balance section, including real gamedata discovery, status and world reset, with host fakes.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
flags=(-std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function -D__fastcall= -ffunction-sections -fdata-sections
    -fsanitize=address,undefined -I"$here/host" -I"$here/../../../core/abi" -I"$here/../../../third_party")
# Only the API-table fake needs global instrumentation off so its unused functions can be GC'd.
# Instrument all globals in the production resource code, especially the section registry array that section 8 grew.
g++ "${flags[@]}" --param=asan-globals=0 -c "$here/balance_section_test.cpp" -o "$out/balance-section-test.o"
g++ "${flags[@]}" -c "$here/../gamedata_res.cpp" -o "$out/balance-section-res.o"
g++ -fsanitize=address,undefined "$out/balance-section-test.o" "$out/balance-section-res.o" \
    -Wl,--gc-sections -o "$out/balance-section-test"
"$out/balance-section-test"
