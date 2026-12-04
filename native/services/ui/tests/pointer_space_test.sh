#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Kiln's pointer while a Kiln screen has the mouse (pointer_space.h): host only, no game, GPU or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/pointer-space-test
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined "$here/pointer_space_test.cpp" -o "$out/pointer_space_test"
"$out/pointer_space_test"
