#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# AI target byte codec host tests (both builds' layouts, invalid layouts), and the layout read from the game's reflection
# (ai_target_layout.h over a fake kiln.types of server 26430253 / client 26430625 and server 27054986), with ASan/UBSan.
# No game or Gate dependencies.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../../build}/world-host-test
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" -o "$out/ai_target_codec_test" "$here/ai_target_codec_test.cpp"
"$out/ai_target_codec_test"
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" -o "$out/ai_target_layout_test" "$here/ai_target_layout_test.cpp"
"$out/ai_target_layout_test"
