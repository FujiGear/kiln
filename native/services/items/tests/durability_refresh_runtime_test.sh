#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Production gear queue and durability sweep lifecycle, with host fakes; no game, Windows code or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/items-host-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -pthread -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Wno-missing-field-initializers \
    -fsanitize=address,undefined -fno-sanitize-recover=all -D__fastcall= '-D__except(...)=catch(...)' \
    -I"$here/../../content/tests/host" -I"$here/../../../core/abi" -ffunction-sections -fdata-sections \
    "$here/durability_refresh_runtime_test.cpp" -Wl,--gc-sections -o "$out/durability_refresh_runtime_test"
"$out/durability_refresh_runtime_test"
