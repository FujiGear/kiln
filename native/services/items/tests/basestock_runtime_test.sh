#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Production overlay hook lifecycle with host fakes; no game, Windows runtime or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/items-host-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -pthread -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Wno-missing-field-initializers \
    -fsanitize=address,undefined -fno-sanitize-recover=all -D__fastcall= '-D__except(...)=catch(...)' \
    -I"$here/../../content/tests/host" -I"$here/../../../core/abi" -ffunction-sections -fdata-sections \
    "$here/basestock_runtime_test.cpp" -Wl,--gc-sections -o "$out/basestock_runtime_test"
ASAN_OPTIONS=detect_leaks=0 "$out/basestock_runtime_test"
