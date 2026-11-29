#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the Gate's client-owned kinds (lane G15), with ASan/UBSan: client_gate_test on the real Gate core
# (src/services/gate_core.cpp) and the real actions store (src/services/gate_actions_store.cpp), the kinds as the services
# register them (src/services/client_gate.h) from the generated descriptors (src/gate_schema.g.h), and the services'
# argument mappers (services/*/gate_kind.h).
#   native/core/tests/test-client-gate.sh
# Build output: $KILN_OUT/core-tests (KILN_OUT default native/build).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -I"$here/stubs" -I"$here/../abi" -I"$here/../src" -I"$here/../src/services" -I"$here/../../third_party" \
  -o "$out/client_gate_test" "$here/client_gate_test.cpp" "$here/../src/services/gate_core.cpp" \
  "$here/../src/services/gate_actions_store.cpp"
"$out/client_gate_test"
