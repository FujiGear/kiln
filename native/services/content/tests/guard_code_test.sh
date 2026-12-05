#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.content: the guards' code bytes through kiln.internal.hooks v2, or a direct write with a warning (guard_code_test.cpp),
# on the host.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== guard-code-test (host)"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I"$here/../../../core/abi" \
    "$here/guard_code_test.cpp" -o "$out/guard-code-test"
"$out/guard-code-test"
