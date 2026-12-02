#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Focused kiln.ui.chrome rules and ABI suite; host only, no game, GPU or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/window-skin-test
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I"$here/../../../core/abi" \
    "$here/window_skin_test.cpp" -o "$out/window_skin_test"
"$out/window_skin_test"
