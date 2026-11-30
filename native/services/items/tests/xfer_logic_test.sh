#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.items' transfer hooks: the world check and the sort's kept slots (xfer_logic.h, EMBER #1) on the host, no Wine, no
# game: tests/xfer_logic_test.cpp. Output: $KILN_OUT/items-host-tests.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../../build}/items-host-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" "$here/xfer_logic_test.cpp" -o "$out/xfer_logic_test"
"$out/xfer_logic_test"
