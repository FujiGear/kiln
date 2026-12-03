#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.render v7's world faces (faces_core.h, 0.2.0-dev.32.16): argument checks, limits, the ends, batching and the
# frame budget, culling, the depth math the shaders mirror, the depth tap's command and checks, the capability rows.
# Host only, no game, GPU or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/faces-test
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I"$here/../../../core/abi" \
    -I"$here/../../../third_party/imgui/vulkan-headers/include" "$here/faces_test.cpp" -o "$out/faces_test"
"$out/faces_test"
