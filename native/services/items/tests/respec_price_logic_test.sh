#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# respec-apis (0.2.0-dev.32.11): the skill reset's payment sources in the payer's order (craft_sources.h
# respec_pay_sources) on the host, no Wine, no game: tests/respec_price_logic_test.cpp. Output: $KILN_OUT/items-host-tests.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../../build}/items-host-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" "$here/respec_price_logic_test.cpp" -o "$out/respec_price_logic_test"
"$out/respec_price_logic_test"
