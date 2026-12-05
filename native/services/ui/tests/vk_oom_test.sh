#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Real Vulkan backend with a fake driver, host-only. No game, GPU, Wine or native DLL build.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/ui-vk-oom-test
mkdir -p "$out"
imgui=$here/../../../third_party/imgui
san=(-fsanitize=address,undefined -fno-sanitize-recover=undefined)
for f in imgui imgui_draw imgui_tables imgui_widgets; do
    g++ -std=c++20 -O1 -g "${san[@]}" -DNDEBUG -w -I"$imgui" -c "$imgui/$f.cpp" -o "$out/$f.o"
done
g++ -std=c++20 -O1 -g "${san[@]}" -DNDEBUG -DIMGUI_IMPL_VULKAN_NO_PROTOTYPES -DVK_NO_PROTOTYPES -pthread -Wall -Wextra -Wno-missing-field-initializers \
    -I"$imgui" -I"$imgui/vulkan-headers/include" "$here/vk_oom_test.cpp" \
    "$out/imgui.o" "$out/imgui_draw.o" "$out/imgui_tables.o" "$out/imgui_widgets.o" -o "$out/vk_oom_test"
"$out/vk_oom_test"
# Also check the touched external-image registry class: a failed descriptor releases its new view immediately.
g++ -std=c++20 -O1 -g "${san[@]}" -pthread -Wall -Wextra -I"$imgui/vulkan-headers/include" \
    "$here/vk_external_test.cpp" -o "$out/vk_external_test"
"$out/vk_external_test"
# Exercise the production depth-copy entry point without building the Windows-only faces translation unit.
python3 -I - "$here/../faces.cpp" "$out/faces_copy_under_test.inc" <<'PY'
import pathlib, sys
source = pathlib.Path(sys.argv[1]).read_text()
start = source.index('bool copy_depth(')
end = source.index('\nvoid depth_changed(', start)
pathlib.Path(sys.argv[2]).write_text(source[start:end])
PY
g++ -std=c++20 -O1 -g "${san[@]}" -pthread -Wall -Wextra -Wno-missing-field-initializers \
    -I"$out" -I"$here/../../../core/abi" -I"$imgui/vulkan-headers/include" \
    "$here/faces_copy_stop_test.cpp" -o "$out/faces_copy_stop_test"
"$out/faces_copy_stop_test"
