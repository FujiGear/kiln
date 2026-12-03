#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/gameplay-event-layout
mkdir -p "$out"
g++ -std=c++20 -O1 -g -pthread -Wall -Wextra -ffunction-sections -fdata-sections -Wl,--gc-sections -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" -I"$here/../../items/tests" -I"$here/../../../third_party" \
    "$here/event_layout_test.cpp" -o "$out/test"
"$out/test" "$here/../../../.."
