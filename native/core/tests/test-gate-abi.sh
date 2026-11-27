#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.gate v1 (abi/services/kiln_gate.h) and the Kiln-internal kiln.internal.gate v1 (src/gate_internal.h) and the in-core
# seams (src/services/gate_host.h): the public header compiles alone as C11 and C++20 (its layout asserts hold) on the host
# and for Windows x64; the internal headers as C++20; core/abi holds no binder type (they belong in src/gate_internal.h).
#   native/core/tests/test-gate-abi.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
cxx=${CXX:-$(command -v clang++ || command -v g++)}
cc=${CC:-$(command -v clang || command -v gcc)}
abi=$here/../abi src=$here/../src
n=0
printf '#include "services/kiln_gate.h"\nint kiln_gate_header_ok;\n' |
  "$cc" -std=c11 -Wall -Wextra -Werror -pedantic -fsyntax-only -I"$abi" -x c -; n=$((n + 1))
printf '#include "services/kiln_gate.h"\nint kiln_gate_header_ok;\n' |
  "$cxx" -std=c++20 -Wall -Wextra -Werror -pedantic -fsyntax-only -I"$abi" -x c++ -; n=$((n + 1))
if [[ $("$cc" --version) == *clang* ]]; then
  printf '#include "services/kiln_gate.h"\nint kiln_gate_header_ok;\n' |
    "$cc" --target=x86_64-pc-windows-msvc -ffreestanding -std=c11 -Wall -Wextra -Werror -fsyntax-only -I"$abi" -x c -; n=$((n + 1))
  printf '#include "services/kiln_gate.h"\nint kiln_gate_header_ok;\n' |
    "$cc" --target=x86_64-pc-windows-msvc -ffreestanding -x c++ -std=c++20 -Wall -Wextra -Werror -fsyntax-only -I"$abi" -; n=$((n + 1))
fi
echo "kiln_gate.h: compiles alone as C11 and C++20, host and Windows x64 (layout asserts hold)"
printf '#include "gate_internal.h"\nint kiln_gate_internal_ok;\n' |
  "$cxx" -std=c++20 -Wall -Wextra -Werror -pedantic -fsyntax-only -I"$abi" -I"$src" -x c++ -; n=$((n + 1))
printf '#include "services/gate_host.h"\nint kiln_gate_host_ok;\n' |
  "$cxx" -std=c++20 -Wall -Wextra -Werror -pedantic -fsyntax-only -I"$abi" -I"$src" -x c++ -; n=$((n + 1))
echo "gate_internal.h, gate_host.h (Kiln-internal): compile as C++20 (layout asserts hold)"
if grep -nE 'KilnGateKindDesc|KilnGateFieldDesc|KilnGateBindWrite|KilnGateInternalApi|KilnGateRawBackend|KILN_GATE_BIND_' "$abi/services/kiln_gate.h"; then
  echo "FAIL kiln_gate.h holds a binder type (it belongs in src/gate_internal.h)"
  exit 1
fi
echo "core/abi: no binder type in kiln_gate.h"
echo "test-gate-abi: $n compiles OK"
