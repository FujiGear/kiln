#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of kiln.combat's creatureState binder (../creature_state.h) under the real Gate core, ASan/UBSan.
#   native/services/combat/tests/test-creature-state.sh        (CSTATE_RED=1: without registering the binder)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$(cd "$here/../../.." && pwd)
out=${KILN_OUT:-/tmp/kiln-combat-tests}/combat-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$native/core/abi" -I"$native/core/src" -I"$native/third_party" -o "$out/creature_state_test" "$here/creature_state_test.cpp" \
    "$native/core/src/services/gate_core.cpp" "$native/core/src/services/gate_actions_store.cpp"
"$out/creature_state_test"
