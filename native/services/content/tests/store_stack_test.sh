#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.content: the stack band of the Gate (store_stack_test.cpp: generation-1 registry layers above code, DESIGN 3.2-3.4), on the host.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== store-stack-test (host)"
g++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function -D__fastcall= -ffunction-sections -fdata-sections \
    -fsanitize=address,undefined -fno-sanitize-recover=all -I"$here/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    "$here/store_stack_test.cpp" -Wl,--gc-sections -o "$out/store-stack-test"
"$out/store-stack-test"
