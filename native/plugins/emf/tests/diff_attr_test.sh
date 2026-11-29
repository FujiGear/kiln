#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln-emf's diff attribution (src/diff_attr.h, G5b) over a fake world: host g++, ASan/UBSan, no game, no Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/emf-host-test
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I"$here/../src" "$here/diff_attr_test.cpp" -o "$out/diff_attr_test"
"$out/diff_attr_test"
