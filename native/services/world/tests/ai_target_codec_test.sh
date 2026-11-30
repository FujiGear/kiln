#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Pure AI target byte codec host tests, with ASan/UBSan. No game or Gate dependencies.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../../build}/world-host-test
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -o "$out/ai_target_codec_test" "$here/ai_target_codec_test.cpp"
"$out/ai_target_codec_test"
