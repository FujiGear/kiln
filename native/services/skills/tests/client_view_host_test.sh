#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The existing client-view fixture on a host shim, with no Wine or game process.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/skills-client-view-host
mkdir -p "$out"
printf '#include <cstdint>\ninline uint64_t GetTickCount64() { return 1000; }\n' > "$out/clock.h"
g++ -std=c++20 -O1 -g -pthread -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    '-D__try=try' '-D__except(x)=catch(...)' -include "$out/clock.h" \
    -I"$here/../../content/tests/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    "$here/client_view_native_test.cpp" -o "$out/test"
"$out/test"
