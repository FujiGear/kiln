#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The scrolling pause menu: its rules and the layouts it resolves from sigdb's captures (menu_scroll_test.cpp), and the
# real menu_scroll.cpp callbacks over a nesting-checking game stand-in (menu_scroll_host_test.cpp); no game or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/ui-menu-scroll-test
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -I"$here/../../../core/abi" \
    "$here/menu_scroll_test.cpp" -o "$out/menu_scroll_test"
"$out/menu_scroll_test"
KILN_OUT=$out bash "$here/run-menu-scroll-host.sh"
echo "menu_scroll: all checks passed"
