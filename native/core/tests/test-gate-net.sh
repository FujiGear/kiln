#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host tests of the Gate in multiplayer (G1b), with ASan/UBSan:
#   gate_net_test           requests and views, the pure part (src/services/gate_net.cpp)
#   gate_net_service_test   kiln.internal.gate.net v1 (src/services/gate_net_service.cpp) on the core's frozen seams
#                           (src/services/gate_net_core.h over gate_host.h)
#   gate_g1b_bench          the cost of staging, loading, pumps and view passes (-O2)
#   native/core/tests/test-gate-net.sh
# Build output: $KILN_OUT/core-tests (KILN_OUT default native/build).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
cc=${CC:-$(command -v clang || command -v gcc)}
flags=(-std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined
       -I"$here/stubs" -I"$here/../abi" -I"$here/../src" -I"$here/../src/services" -I"$here/../../third_party")
printf '#include "services/gate_net_abi.h"\nint kiln_gate_net_header_ok;\n' |
  "$cc" -std=c11 -Wall -Wextra -Werror -fsyntax-only -I"$here/../abi" -I"$here/../src" -x c -
printf '#include "services/gate_net_abi.h"\nint kiln_gate_net_header_ok;\n' |
  "$cxx" -std=c++20 -Wall -Wextra -Werror -fsyntax-only -I"$here/../abi" -I"$here/../src" -x c++ -
echo "gate_net_abi.h: compiles as C11 and C++20"
for t in gate_net_test gate_net_service_test; do
  "$cxx" "${flags[@]}" -o "$out/$t" "$here/$t.cpp"
  "$out/$t"
done
# the cost of G1b's passes (-O2, no sanitizers): printed for the report, failed only when wildly over budget
"$cxx" -std=c++20 -O2 -DNDEBUG -Wall -Wextra -Werror -I"$here/stubs" -I"$here/../abi" -I"$here/../src" -I"$here/../src/services" \
  -I"$here/../../third_party" -o "$out/gate_g1b_bench" "$here/gate_g1b_bench.cpp"
"$out/gate_g1b_bench"
