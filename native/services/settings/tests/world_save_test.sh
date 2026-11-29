#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.settings: Save() on a client-hosted world (world_save.cpp) over a fake of the game's save system, on the host,
# with ASan/UBSan.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/settings-tests
mkdir -p "$out"
echo "== settings-world-save-test (host)"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$here/../../../core/abi" "$here/world_save_test.cpp" "$here/../world_save.cpp" -o "$out/settings-world-save-test"
"$out/settings-world-save-test"
