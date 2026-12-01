#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Production armour layout guard with host reflection fakes; no game, Windows runtime or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/items-host-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -pthread -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
    -fsanitize=address,undefined -fno-sanitize-recover=all -D__fastcall= '-D__except(...)=catch(...)' \
    -I"$here/../../content/tests/host" -I"$here/../../../core/abi" -ffunction-sections -fdata-sections \
    "$here/scale_runtime_test.cpp" -Wl,--gc-sections -o "$out/scale_runtime_test"
"$out/scale_runtime_test"
