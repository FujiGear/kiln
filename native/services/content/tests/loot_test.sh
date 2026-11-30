#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Linux host only: synchronous loot listeners, owner retirement and snapshots, with ASan/UBSan. Never Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/content-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -pthread -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" "$here/loot_test.cpp" -o "$out/loot-test"
"$out/loot-test"
