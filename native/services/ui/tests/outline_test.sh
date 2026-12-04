#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Focused outline/append-only render ABI suites: no game, GPU or Wine. --outline-only runs just the shape logic.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to an artifact directory}"
mkdir -p "$KILN_OUT"
flags=(-std=c++20 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined)
g++ "${flags[@]}" -I"$here/../../../third_party" -I"$here/../../../core/abi" "$here/outline_test.cpp" -o "$KILN_OUT/outline_test"
"$KILN_OUT/outline_test"
[[ ${1:-} != --outline-only ]] || exit 0
g++ "${flags[@]}" -I"$here/../../../core/abi" "$here/text_style_test.cpp" -o "$KILN_OUT/text_style_test"
"$KILN_OUT/text_style_test"
imgui=$here/../../../third_party/imgui
objs=()
for f in imgui imgui_draw imgui_tables imgui_widgets; do
    g++ "${flags[@]}" -w -I"$imgui" -c "$imgui/$f.cpp" -o "$KILN_OUT/$f.o"
    objs+=("$KILN_OUT/$f.o")
done
g++ "${flags[@]}" -I"$here/stubs" -I"$here/../../../core/abi" -I"$imgui" -I"$imgui/vulkan-headers/include" "$here/render_host_test.cpp" \
    "${objs[@]}" -o "$KILN_OUT/render_host_test"
"$KILN_OUT/render_host_test"
