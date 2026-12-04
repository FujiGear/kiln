#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Dear ImGui errors in kiln.ui (0.2.0-dev.32.17, imgui_errors.h): imgui_errors_test.cpp on a headless Dear ImGui context
# built with Kiln's configuration (IMGUI_USER_CONFIG="kiln_imconfig.h", imgui_hooks.cpp), ASan/UBSan, asserts on (no
# NDEBUG: a failed IM_ASSERT with no hook would abort). First the control: the same mistake with ImGui's defaults and
# NDEBUG, kiln.ui's configuration up to 0.2.0-dev.32.16, must show the error box. No game, GPU or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/ui-imgui-errors-test
mkdir -p "$out/kiln" "$out/base"
ui=$here/..
imgui=$here/../../../third_party/imgui
san=(-fsanitize=address,undefined -fno-sanitize-recover=undefined)
kcfg=(-DIMGUI_USER_CONFIG='"kiln_imconfig.h"' -I"$ui")
for f in imgui imgui_draw imgui_tables imgui_widgets; do
    g++ -std=c++20 -O1 -g -w "${san[@]}" "${kcfg[@]}" -I"$imgui" -c "$imgui/$f.cpp" -o "$out/kiln/$f.o" &
    g++ -std=c++20 -O1 -g -w -DNDEBUG "${san[@]}" -I"$imgui" -c "$imgui/$f.cpp" -o "$out/base/$f.o" &
done
g++ -std=c++20 -O1 -g -Wall -Wextra "${san[@]}" -I"$ui" -c "$ui/imgui_hooks.cpp" -o "$out/kiln/imgui_hooks.o" &
wait
kobjs=() bobjs=()
for f in imgui imgui_draw imgui_tables imgui_widgets; do kobjs+=("$out/kiln/$f.o"); bobjs+=("$out/base/$f.o"); done

g++ -std=c++20 -O1 -g -Wall -Wextra -DNDEBUG -DIMERR_BASE "${san[@]}" -I"$imgui" "$here/imgui_errors_test.cpp" "${bobjs[@]}" \
    -o "$out/imgui_errors_base"
"$out/imgui_errors_base"  # exit 0: the box shows with 0.2.0-dev.32.16's configuration

g++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function "${san[@]}" "${kcfg[@]}" -I"$here/../../../core/abi" \
    -I"$here/../../../third_party" -I"$imgui" "$here/imgui_errors_test.cpp" "${kobjs[@]}" "$out/kiln/imgui_hooks.o" \
    -o "$out/imgui_errors_test"
"$out/imgui_errors_test"
# The real looks (style.cpp) must also tolerate fonts already popped by window recovery before RestoreLooks.
g++ -std=c++20 -O1 -g -Wall -Wextra -pthread "${san[@]}" "${kcfg[@]}" -I"$here/stubs" \
    -I"$here/../../../core/abi" -I"$imgui" -I"$here/../../../third_party" "$here/style_host_test.cpp" \
    "${kobjs[@]}" "$out/kiln/imgui_hooks.o" -o "$out/style_host_test"
"$out/style_host_test"
echo "imgui_errors: all checks passed"
