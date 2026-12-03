#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/transform-source
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I"$here/../../../core/abi" -I"$here/../../../third_party" "$here/transform_source_test.cpp" -o "$out/test"
"$out/test" "$here/../../../../sigdb/types"
