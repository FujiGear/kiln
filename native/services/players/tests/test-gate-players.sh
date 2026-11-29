#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the Gate's playerState binder (native/services/players/gate_players.cpp, lane G8) on the real Gate core and
# G10's action store, over a fake game, with ASan/UBSan: tests/gate_players_test.cpp. Build output: $KILN_OUT/players-tests.
#   native/services/players/tests/test-gate-players.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$here/../../..
out=${KILN_OUT:-$native/build}/players-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$native/core/abi" -I"$native/core/src" -I"$native/third_party" -I"$here/.." -o "$out/gate_players_test" \
    "$here/gate_players_test.cpp" "$here/../gate_players.cpp" "$native/core/src/services/gate_core.cpp" \
    "$native/core/src/services/gate_actions_store.cpp"
"$out/gate_players_test"
