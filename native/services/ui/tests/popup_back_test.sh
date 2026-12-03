#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# One press of Esc / B, one effect, when Dear ImGui closed one of its pop-ups with it (popup_back.h, GitHub kiln#182): a
# headless Dear ImGui context under ASan/UBSan; no game, GPU or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/ui-popup-back-test
mkdir -p "$out"
imgui=$here/../../../third_party/imgui
objs=()
for f in imgui imgui_draw imgui_tables imgui_widgets; do
    [[ $out/$f.o -nt $imgui/$f.cpp ]] || g++ -std=c++20 -O1 -g -w -fsanitize=address,undefined -I"$imgui" -c "$imgui/$f.cpp" -o "$out/$f.o" &
done
wait
for f in imgui imgui_draw imgui_tables imgui_widgets; do objs+=("$out/$f.o"); done
g++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" -I"$imgui" "$here/popup_back_test.cpp" "${objs[@]}" -o "$out/popup_back_test"
"$out/popup_back_test"
echo "popup_back: all checks passed"
