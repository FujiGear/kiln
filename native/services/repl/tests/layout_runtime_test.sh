#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?runner must provide fixture output directory}
mkdir -p "$out"
"${CXX:-c++}" -std=c++20 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer -g \
    "$here/layout_runtime_test.cpp" -o "$out/layout-runtime-test"
"$out/layout-runtime-test"
