#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host tests of the build-pack loader (native/core/src/packs.cpp) and the build record's source (config.cpp), with
# ASan/UBSan, plus the overlay load in sigdb (sigdb_runtime_test.cpp's overlay case runs in test-sigdisk.sh):
#   native/core/tests/test-packs.sh
# Build output: $KILN_OUT/core-tests (KILN_OUT default native/build).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/stubs" -I"$here/../abi" -I"$here/../src" -I"$here/../../third_party" \
    -o "$out/packs_test" "$here/packs_test.cpp"
"$out/packs_test" "$out"
# boot reads the pack before the record and the definitions: select() right after the side is known, set into config
# before build_verified, the overlay handed to sigdb with the definitions, and boot.json's buildPack
python3 -I - "$here/../src/boot.cpp" <<'PY'
import re, sys
code = open(sys.argv[1]).read()
body = code[code.find("\nvoid boot() {"):]
at = lambda s: body.find(s)
def need(ok, what):
    if not ok:
        sys.exit("FAIL boot.cpp: " + what)
    print("PASS boot.cpp: " + what)
s, c, v = at("packs::select("), at("set_build_pack("), at("build_verified(side, image().sha256, &note)")
r = at("sigdb::load_and_resolve(definitions, overlay)")
need(0 <= at("apply_side(side);") < s < c < v and body.count("packs::select(") == 1,
     "the pack is chosen once, after the side is known, and set before the record is read")
need(v < r, "the definitions resolve with the pack's overlay, after the record")
need('"buildPack"' in code, "boot.json says which pack is used and why the others are not")
PY
