#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the Gate's itemState and inventoryState binders (native/services/items/gate_items.cpp, lane G8) on the real
# Gate core and G10's action store, over a fake game, with ASan/UBSan: tests/gate_items_test.cpp. Output: $KILN_OUT/items-gate-tests.
#   native/services/items/tests/test-gate-items.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$here/../../..
out=${KILN_OUT:-$native/build}/items-gate-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$native/core/abi" -I"$native/core/src" -I"$native/third_party" -I"$here/.." -o "$out/gate_items_test" \
    "$here/gate_items_test.cpp" "$here/../gate_items.cpp" "$here/../gate_items_front.cpp" "$here/../stamps.cpp" \
    "$native/core/src/services/gate_core.cpp" \
    "$native/core/src/services/gate_actions_store.cpp"
"$out/gate_items_test"
