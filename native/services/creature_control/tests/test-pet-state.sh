#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of kiln.pets' petState binder (../pet_state.h) under the real Gate core and action store, ASan/UBSan.
#   native/services/creature_control/tests/test-pet-state.sh        (PETSTATE_RED=1: without registering the binder)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$(cd "$here/../../.." && pwd)
out=${KILN_OUT:-/tmp/kiln-creature-control-tests}/creature-control-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$native/core/abi" -I"$native/core/src" -I"$native/third_party" -o "$out/pet_state_test" "$here/pet_state_test.cpp" \
    "$native/core/src/services/gate_core.cpp" "$native/core/src/services/gate_actions_store.cpp"
"$out/pet_state_test"
