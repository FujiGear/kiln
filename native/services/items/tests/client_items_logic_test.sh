#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.items.client's moves, the pure part (client_items_logic.h, since 0.2.0-dev.32.13): the UI command layout, the command
# id in UiDispatch's tables, the move rules, the command bytes and the queue (tests/client_items_test.cpp), on the host: no
# Wine, no game. Output: $KILN_OUT/items-host-tests.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../../build}/items-host-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" "$here/client_items_test.cpp" -o "$out/client_items_test"
"$out/client_items_test"
