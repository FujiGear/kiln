#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of kiln.combat's binder glue (../gate_binder.cpp: kiln.world looked up until it is there) under the real Gate core,
# ASan/UBSan.   native/services/combat/tests/test-gate-binder.sh   (GATE_BINDER_SRC=<file>: another gate_binder.cpp, the red run)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$(cd "$here/../../.." && pwd)
out=${KILN_OUT:-/tmp/kiln-combat-tests}/combat-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Werror -pthread \
    -I"$native/core/abi" -I"$native/core/src" -I"$native/third_party" -I"$native/services/combat" -o "$out/gate_binder_test" \
    "$here/gate_binder_test.cpp" "${GATE_BINDER_SRC:-$native/services/combat/gate_binder.cpp}" \
    "$native/core/src/services/gate_core.cpp" "$native/core/src/services/gate_actions_store.cpp"
"$out/gate_binder_test"
