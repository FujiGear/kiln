#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The Gate (lane G4): a data pack of a mod built for the Gate as that mod's registry edits (pack_lowering.cpp): each section and
# value form lowered or kept with its reason, the IR read back by the registry's reader against the generated schema, and the
# edits composed with the stage's rules (generation-1 rows of the mod, the raw cover and the raw fallback). Host, ASan/UBSan.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== pack-lowering-test (host)"
g++ -std=c++20 -O1 -g -Wall -Wextra -Wno-unused-function -Wno-missing-field-initializers -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$here/../../../third_party" "$here/pack_lowering_test.cpp" "$here/../pack_lowering.cpp" "$here/../gear.cpp" \
    "$here/../registry/ir.cpp" "$here/../registry/compose.cpp" -o "$out/pack-lowering-test"
"$out/pack-lowering-test"
