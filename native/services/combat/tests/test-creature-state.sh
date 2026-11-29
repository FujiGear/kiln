#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of kiln.combat's creatureState binder (../creature_state.h) under the real Gate core, ASan/UBSan.
#   native/services/combat/tests/test-creature-state.sh        (CSTATE_RED=1: without registering the binder;
#                                                              CSTATE_O2=1: -O2 without sanitizers, for the per-step cost)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$(cd "$here/../../.." && pwd)
out=${KILN_OUT:-/tmp/kiln-combat-tests}/combat-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
flags=(-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined)
[[ -n ${CSTATE_O2:-} ]] && flags=(-O2 -DNDEBUG)
"$cxx" -std=c++20 "${flags[@]}" -Wall -Wextra -Werror -pthread \
    -I"$native/core/abi" -I"$native/core/src" -I"$native/third_party" -o "$out/creature_state_test${CSTATE_O2:+_o2}" "$here/creature_state_test.cpp" \
    "$native/core/src/services/gate_core.cpp" "$native/core/src/services/gate_actions_store.cpp"
"$out/creature_state_test${CSTATE_O2:+_o2}"
