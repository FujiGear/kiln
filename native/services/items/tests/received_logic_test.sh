#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.items.received's pure part (received_logic.h, 0.2.0-dev.32.11; the replaced item since 0.2.0-dev.32.12): which items
# of a committed transaction players received, from where, and what a declared replacement took their place of, on fake
# transactions (tests/received_test.cpp), on the host: no Wine, no game. The hook against the fake inventory world is
# items-move-test's mode "received" (run.sh). Output: $KILN_OUT/items-host-tests.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../../build}/items-host-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" "$here/received_test.cpp" -o "$out/received_test"
"$out/received_test"
