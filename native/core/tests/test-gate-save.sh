#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host tests of the Gate's saved records (G1b), with ASan/UBSan (multiplayer: test-gate-net.sh):
#   gate_save_test          the engine (src/services/gate_save.cpp): format 1, migration, load rules, staging
#   gate_save_core_test     the engine on the Gate core's frozen seams (src/services/gate_save_core.h over gate_host.h)
#   gate_save_service_test  kiln.internal.gate.records v1 (src/services/gate_save_service.cpp, gate_save_abi.h)
#   gate_g1b_core_test      G1b on the real Gate core (gate_core.cpp): saves, a restart, requests and views
#   native/core/tests/test-gate-save.sh
# Build output: $KILN_OUT/core-tests (KILN_OUT default native/build).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
cc=${CC:-$(command -v clang || command -v gcc)}
flags=(-std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined
       -I"$here/stubs" -I"$here/../abi" -I"$here/../src" -I"$here/../src/services" -I"$here/../../third_party")
# the Kiln-internal table's header compiles as C11 and C++20 (its layout asserts hold)
printf '#include "services/gate_save_abi.h"\nint kiln_gate_records_header_ok;\n' |
  "$cc" -std=c11 -Wall -Wextra -Werror -fsyntax-only -I"$here/../abi" -I"$here/../src" -x c -
printf '#include "services/gate_save_abi.h"\nint kiln_gate_records_header_ok;\n' |
  "$cxx" -std=c++20 -Wall -Wextra -Werror -fsyntax-only -I"$here/../abi" -I"$here/../src" -x c++ -
echo "gate_save_abi.h: compiles as C11 and C++20"
for t in gate_save_test gate_save_core_test gate_save_service_test; do
  "$cxx" "${flags[@]}" -o "$out/$t" "$here/$t.cpp"
  "$out/$t"
done
# G1b on the real Gate core (src/services/gate_core.cpp, G1a): the engine and both adapters over gate_host.h
"$cxx" "${flags[@]}" -o "$out/gate_g1b_core_test" "$here/gate_g1b_core_test.cpp" "$here/../src/services/gate_core.cpp"
"$out/gate_g1b_core_test"
