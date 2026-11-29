#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Villager combat bodies (villagercombat.hpp): a block read, checked and expanded into resource patches, on the host.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I"$here/../../../third_party" \
    "$here/villagercombat_test.cpp" -o "$out/villagercombat-test"
"$out/villagercombat-test"
