#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the foreign-hook diagnosis (services/hooks_foreign.h and the code registry's first_foreign_locked,
# services/hooks_code.h) on a synthetic process, with ASan/UBSan. Instruction lengths come from the vendored Zydis,
# built here for the host:
#   native/core/tests/test-hooks-foreign.sh
# Build output: $KILN_OUT/core-tests (KILN_OUT default native/build).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
cc=${CC:-$(command -v clang || command -v gcc)}
zy=$here/../../third_party/safetyhook
defs=(-DZYDIS_STATIC_BUILD -DZYCORE_STATIC_BUILD)
[[ $out/zydis-host.o -nt $zy/Zydis.c ]] || "$cc" -O1 -w "${defs[@]}" -I"$zy" -c -o "$out/zydis-host.o" "$zy/Zydis.c"
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=all "${defs[@]}" \
    -I"$here/../abi" -I"$here/../src" -I"$zy" \
    -o "$out/hooks_foreign_test" "$here/hooks_foreign_test.cpp" "$out/zydis-host.o"
"$out/hooks_foreign_test"
