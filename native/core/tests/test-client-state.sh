#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host tests of kiln.client's state answer (services/client_state.h; client.cpp c_state, checked as source):
#   native/core/tests/test-client-state.sh asan    (ASan/UBSan; default)
#   native/core/tests/test-client-state.sh tsan    (ThreadSanitizer)
# Build output: $KILN_OUT/core-tests.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?}/core-tests
mkdir -p "$out"
mode=${1:-asan}
case "$mode" in
  asan) sanitizer=address,undefined ;;
  tsan) sanitizer=thread ;;
  *) printf 'expected asan or tsan\n' >&2; exit 2 ;;
esac
"${CXX:-clang++}" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread \
  -fsanitize="$sanitizer" -fno-sanitize-recover=all \
  -I"$here/../abi" -I"$here/../src" "$here/client_state_test.cpp" \
  -o "$out/client_state_test-$mode"
timeout 300 "$out/client_state_test-$mode" "$here/../src/services/client.cpp"
