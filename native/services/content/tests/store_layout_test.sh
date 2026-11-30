#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.content: the store's layout flag (StoreLeafPuts, store_layout_pending) and the cost of a flush per value against one flush
# (store_layout_test.cpp, EMBER #3), over the real store.cpp and a read-only mapping written through mprotect, on the host.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== store-layout-test (host)"
g++ -std=c++20 -O2 -g -Wall -Wextra -Wno-unused-function -D__fastcall= -ffunction-sections -fdata-sections \
    -fsanitize=address,undefined -fno-sanitize-recover=all -I"$here/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    "$here/store_layout_test.cpp" -Wl,--gc-sections -o "$out/store-layout-test"
ASAN_OPTIONS=detect_leaks=0 "$out/store-layout-test"
