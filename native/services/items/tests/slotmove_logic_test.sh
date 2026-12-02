#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.items' moves within one owner (KILN_ITEMS_MOVE_WITHIN, since 0.2.0-dev.32.11): the request check, the cell rules,
# the plan (move, merge, swap), the after-check and the ledger (slotmove_logic.h) on the host, no Wine, no game:
# tests/slotmove_logic_test.cpp. The engine against the fake inventory world is items-move-test's mode "within" (run.sh).
# Output: $KILN_OUT/items-host-tests.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../../build}/items-host-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" "$here/slotmove_logic_test.cpp" -o "$out/slotmove_logic_test"
"$out/slotmove_logic_test"
