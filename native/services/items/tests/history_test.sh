#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/history
mkdir -p "$out"
g++ -std=c++20 -O1 -g -pthread -Wall -Wextra -Wno-mismatched-new-delete -fsanitize=undefined -fno-sanitize-recover=undefined \
    -I"$here/../../../core/abi" "$here/history_test.cpp" -o "$out/history_test"
"$out/history_test"
