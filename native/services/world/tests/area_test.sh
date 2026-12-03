#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.world.area's logic (area_core.h) on the host, with ASan/UBSan: lease budgets and refusals, owner scoping, expiry
# and end reasons, the published points under one writer and three readers, and what each hook does to the game's bytes
# (a fake layout and the one sigdb captures on the pinned builds). No game, no Gate.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../../build}/world-host-test
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" -o "$out/area_test" "$here/area_test.cpp"
"$out/area_test"
