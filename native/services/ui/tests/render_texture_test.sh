#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.render v6's render textures (render_texture_core.h, 0.2.0-dev.32.13): limits, refusals, the capture budget, the
# ends and read-back conversion. Host only, no game, GPU or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/render-texture-test
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$here/../../../core/abi" \
    -I"$here/../../../third_party/imgui/vulkan-headers/include" "$here/render_texture_test.cpp" -o "$out/render_texture_test"
"$out/render_texture_test"
